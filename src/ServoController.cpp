/*
 * SPDX-FileCopyrightText: 2025-2026 Juergen Winkler <MobaLedLib@gmx.at>
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The ServoController class manages a single servo motor using PWM on a specified pin.
 * It handles target and current positions, speed limiting, minimum and maximum bounds,
 * and optional inversion. The class supports smooth movement towards target positions,
 * disabling the PWM signal, and manages multiple instances via a linked list.
 * Servo positions are updated periodically using a timer callback.
 */

#include "MLLServoConfigurator.h"
#include "ServoController.h"
#include "hardware/sync.h"
#include "hardware/pwm.h"

ServoController* ServoController::first = NULL;
ServoController* ServoController::last = NULL;

ServoController::ServoController(uint8_t pin, uint16_t min, uint16_t max, uint16_t speed)
{
  // a 50hz PWM
  // PWM - Periode is 20.000 microseconds(µs)
  // frequency = 1 / Periode
  // 20.000 µs = 20 ms = 0,02 Sekunden
  // 1 / 0,02 s = 50 Hz

  digitalWrite(pin, LOW);
  pwm = new RP2040_PWM(pin, 50, 0);
  digitalWrite(pin, LOW);
  this->pin = pin;
  this->min = min;
  this->max = max;
  this->speed = speed;
  lowerLimit = min;
  upperLimit = max;
  forceSet = 0;
  target = current = -1;
  writtenPos = outputPos = -1;
  writeTime = 0;
  writePending = false;
  lastValue = 0;
  disabled = true;
  pwm->setPWM_Int(pin, 50, 0);

  // The list is used by the timer interrupt, so the new entry has to be complete before it is added
  next = NULL;
  const uint32_t irq = save_and_disable_interrupts();
  const bool isFirst = first == NULL;
  if (isFirst) first = this;
  else last->next = this;
  last = this;
  restore_interrupts(irq);

  if (isFirst)
  {
    add_repeating_timer_us(20000, ServoController::repeating_timer_callback, NULL, &rTimer);    // 20ms timer for movement of the servo to target value
  }
}

void ServoController::setCurrent(uint16_t value)
{
  if (value < min) current = min;
  else if (value > max) current = max;
  else current = value;
  target = current;
  writtenPos = outputPos = current;
}

bool ServoController::setTarget(uint16_t value, bool checkLimits, bool immediateMove)
{
  if (value<1) return false;            // MLL sends 0 for pattern after restart - ignore that values(workaround until store_status for pattern works with MLL)

  if (!immediateMove)
  {
    if (value == current && !immediateMove)
    {
      target = current;
      lastValue = value;    // otherwise a return to the previous value is ignored if it was replaced before the movement started
      return true;
    }
    if (lastValue == value) return false;   // value didn't change
  }
  if (disabled)         // re-enable PWM
  {
    MLLSC_LOG(1, "P%d : enable servo\n", pin);
    disabled = false;
  }
  lastValue = value;
  
  if (checkLimits)
  {
    if (lowerLimit < upperLimit)  // normal direction
    {
      if (value > upperLimit) target = upperLimit;
      else if (value < lowerLimit) target = lowerLimit;
      else target = value;
    }
    else                      // inverted direction
    {
      if (value < upperLimit) target = upperLimit;
      else if (value > lowerLimit) target = lowerLimit;
      else target = value;
    }
  }
  else
  {
    if (value > max) target = max;
    else if (value < min) target = min;
    else target = value;
  }
  if (immediateMove)
  {
    current = target;
    forceSet = 10;
    MLLSC_LOG(1, "P%d : immediate move to %d\n", pin, target);
  }
  else
  {
    MLLSC_LOG(1, "P%d : new target value %d\n", pin, target);
  }
  return true;
}
  
// The PWM uses a new value not before the start of the next period
bool ServoController::isOutputPending() const
{
  if (!writePending) return false;
  const uint32_t elapsed = time_us_32() - writeTime;
  if (elapsed >= 20000) return false;
  const uint slice = pwm_gpio_to_slice_num(pin);
  const uint32_t sincePeriodStart = (uint32_t)pwm_get_counter(slice) * 20000 / (pwm_hw->slice[slice].top + 1);
  return elapsed <= sincePeriodStart;
}

void ServoController::setDutyCycle()
{
  if (writePending && !isOutputPending())
  {
    outputPos = writtenPos;
    writePending = false;
  }
  if (forceSet==0)
  {
    if (disabled) return;
    if (current == target) return;
  }
  else
  {
    --forceSet;
  }
  if (current==-1) // initial value
  {
    current=target;
  }

  if (speed == 0)
  {
    current = target;
  }
  else
  {
    int diff = target - current;
    if (abs(diff) > speed)
    {
      diff = speed * (diff < 0 ? -1 : 1);
    }
    current += diff;
  }
  if (disabled) 
    pwm->setPWM_Int(pin, 50, 0);
  else
  {
    pwm->setPWM_Int(pin, 50, current);
    if (current != writtenPos)
    {
      writtenPos = current;
      writeTime = time_us_32();
      writePending = true;
    }
  }
  //MLLSC_LOG(1, "P%d : duty cycle target %d current %d\n", pin, target, current);
}

void ServoController::disable()
{
  bool switchedOff = false;
  const uint32_t irq = save_and_disable_interrupts();   // the timer interrupt must not move the servo meanwhile
  if (!disabled && forceSet==0)   // don't disable the servo if we are currently moving
  {
    if (isOutputPending())
    {
      // The last step isn't output any longer, so the servo is still at the previous position
      current = outputPos;
    }
    writtenPos = outputPos = current;
    writePending = false;
    if (current != target)
    {
      // The movement ends here. Without this the same target value is ignored afterwards
      target = current;
      lastValue = 0;
    }
    pwm->setPWM_Int(pin, 50, 0);
    //digitalWrite(pin, HIGH);      // deaktivierter Zustand = HIGH
    disabled = true;
    switchedOff = true;
  }
  restore_interrupts(irq);
  if (switchedOff) MLLSC_LOG(1, "P%d : disable servo\n", pin);
}

void ServoController::onTimer()
{
    setDutyCycle();
}

bool ServoController::repeating_timer_callback(struct repeating_timer *t)
{
    ServoController* current = first;
    while(current!=NULL)
    {
        current->onTimer();
        current = current->next;
    }
    return true;
}

void ServoController::setLowerLimit(uint16_t value)
{
  if (value < min) lowerLimit = min;
  else if (value > max) lowerLimit = max;
  else lowerLimit = value;
}

void ServoController::setUpperLimit(uint16_t value)
{
  if (value < min) upperLimit = min;
  else if (value > max) upperLimit = max;
  else upperLimit = value;
}

bool ServoController::isMoving() const
{
  return current != target || forceSet > 0 || (!disabled && isOutputPending());
}

bool ServoController::isInverted() const
{
  return upperLimit<lowerLimit;
}

bool ServoController::isReady() const
{
  return current != -1;
}

uint8_t ServoController::getPin() const
{
  return pwm->getPin();
}