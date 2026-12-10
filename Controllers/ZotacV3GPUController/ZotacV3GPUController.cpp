/*---------------------------------------------------------*\
| ZotacV3GPUController.cpp                                  |
|                                                           |
|   Driver for ZOTAC V3 GPU (register 0x5A protocol)        |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <cstring>
#include "LogManager.h"
#include "ZotacV3GPUController.h"

/*---------------------------------------------------------*\
| Packet layout (32 bytes, register 0x5A)                   |
|                                                           |
|   Write: [0] 0x00                                         |
|          [1] 0x01                                         |
|          [2] mode                                         |
|          [3] red  [4] green  [5] blue                     |
|          [6] per-mode constant (0x2D or 0x14)             |
|          [7] 0x0A                                         |
|          [8] color swatch index (FireStorm UI, no visible |
|              effect)                                      |
|          [9..31] 0x00                                     |
|                                                           |
|   Read:  [0..9]  ASCII version, e.g. "N702E-1002"         |
|          [10..17] bytes [1..8] of the last write          |
|                                                           |
| Bytes [6] and [7] could not be changed from FireStorm on  |
| the card this was captured from (brightness and speed are |
| greyed out), so the values FireStorm sends are reused.    |
|                                                           |
| The card keeps the last written state, so writes are      |
| assumed to go to non-volatile memory with limited write   |
| endurance (SignalRGB does not support ZOTAC GPUs for this |
| reason). Writes are therefore rate limited: the first     |
| change after a pause is written immediately, further      |
| changes are merged and the latest one is written by a     |
| background thread at most once per second. If updates     |
| keep arriving (e.g. a streaming effect), the limit drops  |
| to once per minute until updates stop for 5 seconds.      |
\*---------------------------------------------------------*/

ZotacV3GPUController::ZotacV3GPUController(i2c_smbus_interface* bus, u8 dev, std::string dev_name, bool owns_bus)
{
    this->bus       = bus;
    this->owns_bus  = owns_bus;
    this->dev       = dev;
    this->name      = dev_name;
    this->mode      = ZOTAC_V3_GPU_MODE_STATIC;
    this->color     = ToRGBColor(0, 0, 0);
    this->swatch    = 0x00;

    this->last_packet_valid = false;
    memset(this->last_packet, 0, sizeof(this->last_packet));

    this->pending           = false;
    memset(this->pending_packet, 0, sizeof(this->pending_packet));
    this->limited_writes    = 0;
    this->throttled         = false;
    this->running           = true;

    ReadState();

    writer_thread = std::thread(&ZotacV3GPUController::WriterThread, this);
}

ZotacV3GPUController::~ZotacV3GPUController()
{
    /*-----------------------------------------------------*\
    | Stop the writer thread, then write the last requested |
    | state if it is still pending                          |
    \*-----------------------------------------------------*/
    {
        std::lock_guard<std::mutex> lock(mutex);
        running = false;
    }
    cv.notify_all();

    if(writer_thread.joinable())
    {
        writer_thread.join();
    }

    if(pending)
    {
        CommitPacket(pending_packet);
        pending = false;
    }

    /*-----------------------------------------------------*\
    | On Windows the detector may create a dedicated NvAPI  |
    | bus for this controller, which it hands over to us    |
    \*-----------------------------------------------------*/
    if(owns_bus)
    {
        delete bus;
    }
}

std::string ZotacV3GPUController::GetDeviceLocation()
{
    std::string return_string(bus->info.device_name);
    char addr[5];
    snprintf(addr, 5, "0x%02X", dev);
    return_string.append(", address ");
    return_string.append(addr);
    return("I2C: " + return_string);
}

std::string ZotacV3GPUController::GetName()
{
    return(name);
}

std::string ZotacV3GPUController::GetVersion()
{
    return(version);
}

unsigned char ZotacV3GPUController::GetMode()
{
    return(mode);
}

RGBColor ZotacV3GPUController::GetColor()
{
    return(color);
}

bool ZotacV3GPUController::ReadRegister(u8* data)
{
    memset(data, 0, ZOTAC_V3_GPU_PACKET_SIZE);

    return(bus->i2c_smbus_read_i2c_block_data(dev, ZOTAC_V3_GPU_REG, ZOTAC_V3_GPU_PACKET_SIZE, data) == ZOTAC_V3_GPU_PACKET_SIZE);
}

bool ZotacV3GPUController::WritePacket(const u8* data, int length)
{
    return(bus->i2c_smbus_write_i2c_block_data(dev, ZOTAC_V3_GPU_REG, (u8)length, data) >= 0);
}

void ZotacV3GPUController::BuildPacket(u8* data, unsigned char new_mode, RGBColor new_color, unsigned char new_swatch)
{
    memset(data, 0, ZOTAC_V3_GPU_PACKET_SIZE);

    /*-----------------------------------------------------*\
    | Per-mode constant in byte 6, as sent by FireStorm     |
    \*-----------------------------------------------------*/
    u8 mode_constant = 0x2D;

    if(new_mode == ZOTAC_V3_GPU_MODE_BREATH || new_mode == ZOTAC_V3_GPU_MODE_FADE)
    {
        mode_constant = 0x14;
    }

    data[0] = 0x00;
    data[1] = 0x01;
    data[2] = new_mode;
    data[3] = (u8)RGBGetRValue(new_color);
    data[4] = (u8)RGBGetGValue(new_color);
    data[5] = (u8)RGBGetBValue(new_color);
    data[6] = mode_constant;
    data[7] = 0x0A;
    data[8] = new_swatch;
}

bool ZotacV3GPUController::ReadState()
{
    std::lock_guard<std::mutex> lock(mutex);

    u8 data[ZOTAC_V3_GPU_PACKET_SIZE];

    if(!ReadRegister(data))
    {
        return(false);
    }

    version.clear();

    for(int i = 0; i < ZOTAC_V3_GPU_VERSION_LEN && data[i] >= 0x20 && data[i] < 0x7F; i++)
    {
        version.push_back((char)data[i]);
    }

    mode    = data[11];
    color   = ToRGBColor(data[12], data[13], data[14]);
    swatch  = data[17];

    return(true);
}

std::chrono::milliseconds ZotacV3GPUController::CurrentInterval()
{
    return(std::chrono::milliseconds(throttled ? ZOTAC_V3_GPU_THROTTLED_INTERVAL_MS : ZOTAC_V3_GPU_MIN_INTERVAL_MS));
}

/*---------------------------------------------------------*\
| Write a packet unless it is what the card already has.    |
| Must be called with the mutex held.                       |
\*---------------------------------------------------------*/
bool ZotacV3GPUController::CommitPacket(const u8* data)
{
    if(last_packet_valid && memcmp(data, last_packet, ZOTAC_V3_GPU_PACKET_SIZE) == 0)
    {
        return(true);
    }

    if(!WritePacket(data, ZOTAC_V3_GPU_PACKET_SIZE))
    {
        last_packet_valid = false;
        return(false);
    }

    memcpy(last_packet, data, ZOTAC_V3_GPU_PACKET_SIZE);
    last_packet_valid   = true;
    last_packet_time    = std::chrono::steady_clock::now();

    return(true);
}

bool ZotacV3GPUController::SetMode(unsigned char new_mode, RGBColor new_color)
{
    std::lock_guard<std::mutex> lock(mutex);

    u8 data[ZOTAC_V3_GPU_PACKET_SIZE];

    BuildPacket(data, new_mode, new_color, swatch);

    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();

    /*-----------------------------------------------------*\
    | A pause in requests ends streaming protection         |
    \*-----------------------------------------------------*/
    if((now - last_request_time) >= std::chrono::milliseconds(ZOTAC_V3_GPU_IDLE_RESET_MS))
    {
        limited_writes  = 0;
        throttled       = false;
    }

    last_request_time   = now;
    mode                = new_mode;
    color               = new_color;

    /*-----------------------------------------------------*\
    | A write is already scheduled: just update what it     |
    | will write                                            |
    \*-----------------------------------------------------*/
    if(pending)
    {
        memcpy(pending_packet, data, sizeof(pending_packet));
        return(true);
    }

    /*-----------------------------------------------------*\
    | OpenRGB may request a mode update and an LED update   |
    | back to back with identical results; drop the repeat. |
    | Only within a short window, so that re-applying the   |
    | same state later (e.g. after resume) still writes it. |
    \*-----------------------------------------------------*/
    if(last_packet_valid
    && memcmp(data, last_packet, sizeof(data)) == 0
    && (now - last_packet_time) < std::chrono::milliseconds(ZOTAC_V3_GPU_DUPLICATE_WINDOW_MS))
    {
        return(true);
    }

    /*-----------------------------------------------------*\
    | Write immediately if the last write was long enough   |
    | ago, otherwise leave it to the writer thread          |
    \*-----------------------------------------------------*/
    if(!last_packet_valid || (now - last_packet_time) >= CurrentInterval())
    {
        if(!WritePacket(data, ZOTAC_V3_GPU_PACKET_SIZE))
        {
            last_packet_valid = false;
            return(false);
        }

        memcpy(last_packet, data, sizeof(last_packet));
        last_packet_valid   = true;
        last_packet_time    = std::chrono::steady_clock::now();

        return(true);
    }

    memcpy(pending_packet, data, sizeof(pending_packet));
    pending = true;
    cv.notify_all();

    return(true);
}

void ZotacV3GPUController::WriterThread()
{
    std::unique_lock<std::mutex> lock(mutex);

    while(running)
    {
        cv.wait(lock, [this]{ return(pending || !running); });

        if(!running)
        {
            break;
        }

        /*-------------------------------------------------*\
        | Wait until the next write is allowed, or until    |
        | requests have stopped long enough to end          |
        | throttling (so the final state is not held back   |
        | for a whole throttled interval). New requests     |
        | meanwhile only update pending_packet.             |
        \*-------------------------------------------------*/
        std::chrono::steady_clock::time_point due       = last_packet_time + CurrentInterval();
        std::chrono::steady_clock::time_point idle_due  = last_request_time + std::chrono::milliseconds(ZOTAC_V3_GPU_IDLE_RESET_MS);

        if(throttled && idle_due < due)
        {
            due = idle_due;
        }

        if(cv.wait_until(lock, due, [this]{ return(!running); }))
        {
            break;
        }

        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();

        if(throttled && (now - last_request_time) >= std::chrono::milliseconds(ZOTAC_V3_GPU_IDLE_RESET_MS))
        {
            throttled       = false;
            limited_writes  = 0;
        }

        if(!pending || now < last_packet_time + CurrentInterval())
        {
            continue;
        }

        /*-------------------------------------------------*\
        | Requests keep arriving faster than allowed: after |
        | a while treat it as streaming and slow down more  |
        \*-------------------------------------------------*/
        limited_writes++;

        if(!throttled && limited_writes >= ZOTAC_V3_GPU_STREAM_DETECT_WRITES)
        {
            throttled = true;
            LOG_WARNING("[%s] Receiving continuous updates. Limiting writes to one per %d seconds to protect the card's RGB memory. Avoid streaming effects on this device.",
                        name.c_str(), ZOTAC_V3_GPU_THROTTLED_INTERVAL_MS / 1000);
        }

        CommitPacket(pending_packet);
        pending = false;
    }
}
