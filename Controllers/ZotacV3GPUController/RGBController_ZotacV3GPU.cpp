/*---------------------------------------------------------*\
| RGBController_ZotacV3GPU.cpp                              |
|                                                           |
|   RGBController for ZOTAC V3 GPU (register 0x5A protocol) |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include "RGBController_ZotacV3GPU.h"

/**------------------------------------------------------------------*\
    @name ZOTAC 40 series SUPER GPU (V3)
    @category GPU
    @type I2C
    @save :robot:
    @direct :x:
    @effects :white_check_mark:
    @detectors DetectZotacV3GPUControllers
    @comment
        Single-zone ZOTAC cards whose RGB controller sits at I2C
        address 0x4A and is driven with 32 byte reads and writes to
        register 0x5A (controller version N702E-1002 on the RTX 4070
        Ti SUPER Trinity OC White Edition).

        On Windows, ZOTAC FireStorm accesses the controller through
        NvAPI with the DDC flag set, display mask 0x1 and 10 kHz bus
        speed, so the detector creates a dedicated NvAPI bus with
        those settings when the default one gets no response.

        Brightness and speed are not adjustable in ZOTAC FireStorm
        for these cards, so they are not exposed here either.

        To add new cards, add entries in `pci_ids/pci_ids.h` and
        `Controllers/ZotacV3GPUController/ZotacV3GPUControllerDetect.cpp`.
\*-------------------------------------------------------------------*/

RGBController_ZotacV3GPU::RGBController_ZotacV3GPU(ZotacV3GPUController* controller_ptr)
{
    controller              = controller_ptr;

    name                    = controller->GetName();
    vendor                  = "ZOTAC";
    description             = "ZOTAC V3 RGB GPU Device (" + controller->GetVersion() + ")";
    location                = controller->GetDeviceLocation();
    version                 = controller->GetVersion();
    type                    = DEVICE_TYPE_GPU;

    mode Static;
    Static.name             = "Static";
    Static.value            = ZOTAC_V3_GPU_MODE_STATIC;
    Static.flags            = MODE_FLAG_HAS_PER_LED_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    Static.color_mode       = MODE_COLORS_PER_LED;
    modes.push_back(Static);

    mode Breathing;
    Breathing.name          = "Breathing";
    Breathing.value         = ZOTAC_V3_GPU_MODE_BREATH;
    Breathing.flags         = MODE_FLAG_HAS_PER_LED_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    Breathing.color_mode    = MODE_COLORS_PER_LED;
    modes.push_back(Breathing);

    mode Fade;
    Fade.name               = "Spectrum Cycle";
    Fade.value              = ZOTAC_V3_GPU_MODE_FADE;
    Fade.flags              = MODE_FLAG_AUTOMATIC_SAVE;
    Fade.color_mode         = MODE_COLORS_NONE;
    modes.push_back(Fade);

    mode Wink;
    Wink.name               = "Flashing";
    Wink.value              = ZOTAC_V3_GPU_MODE_WINK;
    Wink.flags              = MODE_FLAG_HAS_PER_LED_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    Wink.color_mode         = MODE_COLORS_PER_LED;
    modes.push_back(Wink);

    mode Random;
    Random.name             = "Random";
    Random.value            = ZOTAC_V3_GPU_MODE_RANDOM;
    Random.flags            = MODE_FLAG_HAS_PER_LED_COLOR | MODE_FLAG_AUTOMATIC_SAVE;
    Random.color_mode       = MODE_COLORS_PER_LED;
    modes.push_back(Random);

    SetupZones();

    /*-----------------------------------------------------*\
    | Start from the mode and color stored on the card      |
    \*-----------------------------------------------------*/
    active_mode = 0;

    for(std::size_t mode_idx = 0; mode_idx < modes.size(); mode_idx++)
    {
        if(modes[mode_idx].value == controller->GetMode())
        {
            active_mode = (int)mode_idx;
            break;
        }
    }

    colors[0] = controller->GetColor();
}

RGBController_ZotacV3GPU::~RGBController_ZotacV3GPU()
{
    Shutdown();

    delete controller;
}

void RGBController_ZotacV3GPU::SetupZones()
{
    zone gpu_zone;
    gpu_zone.name           = "GPU";
    gpu_zone.type           = ZONE_TYPE_SINGLE;
    gpu_zone.leds_min       = 1;
    gpu_zone.leds_max       = 1;
    gpu_zone.leds_count     = 1;
    zones.push_back(gpu_zone);

    led gpu_led;
    gpu_led.name            = "GPU LED";
    leds.push_back(gpu_led);

    SetupColors();
}

void RGBController_ZotacV3GPU::DeviceUpdateLEDs()
{
    DeviceUpdateMode();
}

void RGBController_ZotacV3GPU::DeviceUpdateZoneLEDs(int /*zone*/)
{
    DeviceUpdateMode();
}

void RGBController_ZotacV3GPU::DeviceUpdateSingleLED(int /*led*/)
{
    DeviceUpdateMode();
}

void RGBController_ZotacV3GPU::DeviceUpdateMode()
{
    RGBColor color = ToRGBColor(0, 0, 0);

    if(modes[active_mode].color_mode == MODE_COLORS_PER_LED)
    {
        color = colors[0];
    }

    controller->SetMode((unsigned char)modes[active_mode].value, color);
}
