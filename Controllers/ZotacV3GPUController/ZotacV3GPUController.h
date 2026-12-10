/*---------------------------------------------------------*\
| ZotacV3GPUController.h                                    |
|                                                           |
|   Driver for ZOTAC V3 GPU (register 0x5A protocol)        |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <string>
#include "i2c_smbus.h"
#include "RGBController.h"

/*---------------------------------------------------------*\
| All reads and writes are 32 byte transfers to/from a      |
| single register.                                          |
\*---------------------------------------------------------*/
#define ZOTAC_V3_GPU_REG                0x5A
#define ZOTAC_V3_GPU_PACKET_SIZE        0x20
#define ZOTAC_V3_GPU_VERSION_LEN        10

/*---------------------------------------------------------*\
| Write rate limits. Every write is a mode/colour change    |
| that the card keeps across restarts, so it is assumed to  |
| be stored in non-volatile memory with limited endurance.  |
\*---------------------------------------------------------*/
#define ZOTAC_V3_GPU_MIN_INTERVAL_MS            1000    /* At most one write per second           */
#define ZOTAC_V3_GPU_THROTTLED_INTERVAL_MS      60000   /* ... or per minute while streaming       */
#define ZOTAC_V3_GPU_STREAM_DETECT_WRITES       10      /* Consecutive rate-limited writes before  */
                                                        /* switching to the throttled interval     */
#define ZOTAC_V3_GPU_IDLE_RESET_MS              5000    /* Quiet time that ends throttling         */
#define ZOTAC_V3_GPU_DUPLICATE_WINDOW_MS        250     /* Identical requests within this window   */
                                                        /* are dropped                             */

enum
{
    ZOTAC_V3_GPU_MODE_STATIC    = 0x00,
    ZOTAC_V3_GPU_MODE_BREATH    = 0x01,
    ZOTAC_V3_GPU_MODE_FADE      = 0x02,
    ZOTAC_V3_GPU_MODE_WINK      = 0x03,
    ZOTAC_V3_GPU_MODE_RANDOM    = 0x05,
};

class ZotacV3GPUController
{
public:
    ZotacV3GPUController(i2c_smbus_interface* bus, u8 dev, std::string dev_name, bool owns_bus = false);
    ~ZotacV3GPUController();

    std::string             GetDeviceLocation();
    std::string             GetName();
    std::string             GetVersion();

    bool                    ReadState();
    unsigned char           GetMode();
    RGBColor                GetColor();

    bool                    SetMode(unsigned char mode, RGBColor color);

private:
    i2c_smbus_interface*    bus;
    bool                    owns_bus;
    u8                      dev;
    std::string             name;
    std::string             version;
    unsigned char           mode;
    RGBColor                color;
    unsigned char           swatch;

    /*-----------------------------------------------------*\
    | Last packet written to the card                       |
    \*-----------------------------------------------------*/
    bool                    last_packet_valid;
    u8                      last_packet[ZOTAC_V3_GPU_PACKET_SIZE];
    std::chrono::steady_clock::time_point last_packet_time;

    /*-----------------------------------------------------*\
    | Rate limiting                                         |
    \*-----------------------------------------------------*/
    bool                    pending;
    u8                      pending_packet[ZOTAC_V3_GPU_PACKET_SIZE];
    std::chrono::steady_clock::time_point last_request_time;
    unsigned int            limited_writes;
    bool                    throttled;
    bool                    running;
    std::condition_variable cv;
    std::thread             writer_thread;

    std::mutex              mutex;

    void                    BuildPacket(u8* data, unsigned char new_mode, RGBColor new_color, unsigned char new_swatch);
    bool                    WritePacket(const u8* data, int length);
    bool                    ReadRegister(u8* data);
    bool                    CommitPacket(const u8* data);
    std::chrono::milliseconds CurrentInterval();
    void                    WriterThread();
};
