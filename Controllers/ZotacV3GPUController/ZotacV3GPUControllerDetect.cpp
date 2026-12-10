/*---------------------------------------------------------*\
| ZotacV3GPUControllerDetect.cpp                            |
|                                                           |
|   Detector for ZOTAC V3 GPU (register 0x5A protocol)      |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <cstring>
#include <vector>
#include "DetectionManager.h"
#include "i2c_smbus.h"
#include "LogManager.h"
#include "pci_ids.h"
#include "RGBController_ZotacV3GPU.h"
#include "ZotacV3GPUController.h"

#ifdef _WIN32
#include "i2c_smbus_nvapi.h"
#endif

/*---------------------------------------------------------*\
| The register starts with the controller version, e.g.     |
| "N702E-1002"                                              |
\*---------------------------------------------------------*/
static bool ZotacV3ReadRegister(i2c_smbus_interface* bus, u8 i2c_addr, u8* data)
{
    memset(data, 0, ZOTAC_V3_GPU_PACKET_SIZE);

    if(bus->i2c_smbus_read_i2c_block_data(i2c_addr, ZOTAC_V3_GPU_REG, ZOTAC_V3_GPU_PACKET_SIZE, data) != ZOTAC_V3_GPU_PACKET_SIZE)
    {
        return(false);
    }

    return(data[0] == 'N' && data[5] == '-');
}

static bool ZotacV3ReadsVersion(i2c_smbus_interface* bus, u8 i2c_addr)
{
    u8 data[ZOTAC_V3_GPU_PACKET_SIZE];

    return(ZotacV3ReadRegister(bus, i2c_addr, data));
}

#ifdef _WIN32
static i2c_smbus_nvapi* ZotacV3CreateNvAPIBus(i2c_smbus_interface* bus, NV_PHYSICAL_GPU_HANDLE handle, NV_U32 display_mask, NV_I2C_SPEED speed)
{
    i2c_smbus_nvapi* ddc_bus = new i2c_smbus_nvapi(handle, display_mask, speed);

    memcpy(&ddc_bus->info, &bus->info, sizeof(i2c_smbus_info));
    snprintf(ddc_bus->info.device_name, sizeof(ddc_bus->info.device_name), "%s (DDC, display mask 0x%X)", bus->info.device_name, (unsigned int)display_mask);

    return(ddc_bus);
}

/*---------------------------------------------------------*\
| ZOTAC FireStorm reaches this controller through NvAPI     |
| with the DDC flag set, display mask 0x1 and 10 kHz bus    |
| speed (captured with NvAPISpy), which the shared NvAPI    |
| bus does not use. Create a dedicated bus with those       |
| settings, trying 0x1 first and then each connected        |
| display output.                                           |
|                                                           |
| Faster bus speeds were tested on the RTX 4070 Ti SUPER    |
| Trinity OC White Edition and do not work (100-400 kHz are |
| rejected by the driver, 33 kHz returns bad data).         |
\*---------------------------------------------------------*/
static i2c_smbus_interface* ZotacV3FindNvAPIBus(i2c_smbus_interface* bus, u8 i2c_addr, const std::string& name)
{
    i2c_smbus_nvapi* nvapi_bus = dynamic_cast<i2c_smbus_nvapi*>(bus);

    if(nvapi_bus == NULL)
    {
        return(NULL);
    }

    NV_PHYSICAL_GPU_HANDLE  handle          = nvapi_bus->GetHandle();
    std::vector<NV_U32>     display_masks   = { 0x00000001 };
    NV_U32                  connected       = 0;

    if(NvAPI_GPU_GetConnectedOutputs(handle, &connected) == 0)
    {
        for(int bit = 0; bit < 32; bit++)
        {
            NV_U32 mask = (NV_U32)1 << bit;

            if((connected & mask) && mask != 0x00000001)
            {
                display_masks.push_back(mask);
            }
        }
    }

    for(NV_U32 display_mask : display_masks)
    {
        i2c_smbus_nvapi* ddc_bus = ZotacV3CreateNvAPIBus(bus, handle, display_mask, NV_I2C_SPEED::NVAPI_I2C_SPEED_10KHZ);

        if(ZotacV3ReadsVersion(ddc_bus, i2c_addr))
        {
            LOG_DEBUG("[%s] Controller responds via NvAPI DDC access, display mask 0x%X", name.c_str(), (unsigned int)display_mask);
            return(ddc_bus);
        }

        delete ddc_bus;
    }

    return(NULL);
}
#endif

DetectedControllers DetectZotacV3GPUControllers(i2c_smbus_interface* bus, u8 i2c_addr, const std::string& name)
{
    DetectedControllers     detected_controllers;
    i2c_smbus_interface*    rgb_bus     = NULL;
    bool                    owns_bus    = false;

    if(ZotacV3ReadsVersion(bus, i2c_addr))
    {
        rgb_bus = bus;
    }
#ifdef _WIN32
    else
    {
        rgb_bus  = ZotacV3FindNvAPIBus(bus, i2c_addr, name);
        owns_bus = (rgb_bus != NULL);
    }
#endif

    if(rgb_bus == NULL)
    {
        LOG_DEBUG("[%s] No ZOTAC V3 controller found at 0x%02X", name.c_str(), i2c_addr);
        return(detected_controllers);
    }

    ZotacV3GPUController*     controller     = new ZotacV3GPUController(rgb_bus, i2c_addr, name, owns_bus);

    RGBController_ZotacV3GPU* rgb_controller = new RGBController_ZotacV3GPU(controller);

    LOG_INFO("[%s] Found controller version %s", name.c_str(), controller->GetVersion().c_str());

    detected_controllers.push_back(rgb_controller);

    return(detected_controllers);
}

REGISTER_I2C_PCI_DETECTOR("ZOTAC GAMING GeForce RTX 4070 Ti SUPER Trinity OC White Edition", DetectZotacV3GPUControllers, NVIDIA_VEN, NVIDIA_RTX4070TIS_DEV, ZOTAC_SUB_VEN, ZOTAC_RTX4070TIS_TRINITY_WHITE_SUB_DEV, 0x4A);
