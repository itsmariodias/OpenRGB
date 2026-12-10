/*---------------------------------------------------------*\
| RGBController_ZotacV3GPU.h                                |
|                                                           |
|   RGBController for ZOTAC V3 GPU (register 0x5A protocol) |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#pragma once

#include "RGBController.h"
#include "ZotacV3GPUController.h"

class RGBController_ZotacV3GPU : public RGBController
{
public:
    RGBController_ZotacV3GPU(ZotacV3GPUController* controller_ptr);
    ~RGBController_ZotacV3GPU();

    void SetupZones();

    void DeviceUpdateLEDs();
    void DeviceUpdateZoneLEDs(int zone);
    void DeviceUpdateSingleLED(int led);

    void DeviceUpdateMode();

private:
    ZotacV3GPUController* controller;
};
