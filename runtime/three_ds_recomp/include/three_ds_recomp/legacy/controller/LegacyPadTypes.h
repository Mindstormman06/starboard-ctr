#pragma once

#include <cstdint>

#ifndef CONTROLLERBUTTONS_T
#define CONTROLLERBUTTONS_T uint16_t
#endif

#ifndef MAXCONTROLLERS
#define MAXCONTROLLERS 4
#endif

#define BTN_CRIGHT 0x00001
#define BTN_CLEFT 0x00002
#define BTN_CDOWN 0x00004
#define BTN_CUP 0x00008
#define BTN_R 0x00010
#define BTN_L 0x00020
#define BTN_DRIGHT 0x00100
#define BTN_DLEFT 0x00200
#define BTN_DDOWN 0x00400
#define BTN_DUP 0x00800
#define BTN_START 0x01000
#define BTN_Z 0x02000
#define BTN_B 0x04000
#define BTN_A 0x08000

struct OSContPad {
    CONTROLLERBUTTONS_T button;
    int8_t stick_x;
    int8_t stick_y;
    uint8_t err_no;
    float gyro_x;
    float gyro_y;
    int8_t right_stick_x;
    int8_t right_stick_y;
};
