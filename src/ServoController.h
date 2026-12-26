/*
 * SPDX-FileCopyrightText: 2025-2026 Juergen Winkler <MobaLedLib@gmx.at>
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
*/

#pragma once
#include <Arduino.h>
#include "RP2040_PWM.h"

class ServoController 
{
public:
    ServoController(uint8_t pin, uint16_t min, uint16_t max, uint16_t speed);

    void onTimer();

    uint16_t getTarget() { return target; }
    bool setTarget(uint16_t value, bool checkLimits = true, bool immediate = false);
    uint16_t getCurrent() { return current; }
    void setCurrent(uint16_t value);

    uint16_t getUpperLimit() const { return upperLimit; }
    void setUpperLimit(uint16_t value);

    uint16_t getLowerLimit() const { return lowerLimit; }
    void setLowerLimit(uint16_t value);

    uint16_t getSpeed() const { return speed; }
    void setSpeed(uint16_t value) { speed = value; }

    uint16_t getMinimum() const { return min; }
    uint16_t getMaximum() const { return max; }

    uint8_t getPin() const;

    void disable();

    bool isMoving() const;
    bool isReady() const;
    bool isInverted() const;

    static bool repeating_timer_callback(struct repeating_timer *t);
    ServoController* next;
    static ServoController* first;
    static ServoController* last;

protected:
  void setDutyCycle();
  bool isOutputPending() const;

    RP2040_PWM* pwm;
    int         lastValue;
    int         current;
    int         target;
    int         writtenPos;     // position last written to the PWM
    int         outputPos;      // last position for which a pulse was really created
    uint32_t    writeTime;      // time in us when writtenPos was written
    volatile bool writePending; // the PWM uses a new value not before the next period, until then no pulse was created for it
    bool        disabled;  // set to true if PWM should by turned off and pin set to high
    byte        forceSet;  // set to value > 0 to notify onTimer to set the duty cycle even if the target value is reached, e.g. after a new target value is set with immediateMove=true
    uint8_t     pin;
    uint16_t    min;   // the absoulte minimum value for the servo 
    uint16_t    max;   // the absoulte maximum value for the servo

    uint16_t    speed; // the maximum change of the servo position in 1/8 us per 20ms   
    uint16_t    lowerLimit; // the user configured minimum value for the servo position
    uint16_t    upperLimit; // the user configured maximum value for the servo position

    struct repeating_timer rTimer;
};