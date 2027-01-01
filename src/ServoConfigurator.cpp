/*
 * SPDX-FileCopyrightText: 2025-2026 Juergen Winkler <MobaLedLib@gmx.at>
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * ServoConfigurator implements a state machine for configuring up to three servo channels.
 * It translates LED PWM signals into control commands, allows setting min/max limits,
 * speed, and positions, and stores them persistently in flash memory.
 * The class uses StatefulServoController instances for individual servo management
 * and expects regular calls to process() for updates.
 * 
 * ServoConfigurator realisiert eine Zustandsmaschine zur Konfiguration von bis zu drei Servo-Kanälen.
 * Sie übersetzt LED-PWM-Signale in Steuerbefehle, ermöglicht die Einstellung von Min/Max-Grenzen,
 * Geschwindigkeit und Positionen, und speichert diese persistent im Flash-Speicher.
 * Die Klasse nutzt StatefulServoController-Instanzen für die individuelle Servo-Verwaltung
 * und erwartet regelmäßige Aufrufe von process() zur Aktualisierung.
 *
 * This class is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This class is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this class; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301 USA
*/

#include "ServoConfigurator.h"
#include "MLLServoConfigurator.h"

#include "StatefulServoController.h"

using eAction = ServoConfigurator::eAction;
using eButton = ServoConfigurator::eButton;
using eState = ServoConfigurator::eState;
using eButtonMode = ServoConfigurator::eButtonMode;

#define SERVO_MAX_VALUE 220
#define SERVO_MIN_VALUE_TINY 10
#define SERVO_MAX_VALUE_TINY 210

#define NO_SERVO_SEL 0xff

#define MIN_SERVO         ( 500*5)  // [us]/5   Die Servos haben ganz unterschiedliche PWM Bereiche
#define MAX_SERVO         (2500*5)  //   "      - SG90 hat den groessten Bereich von 600-2700us
#define DEF_MIN_SERVO     (1000*5)  //   "      Default values used if the EEPROM values are wrong
#define DEF_MAX_SERVO     (1500*5)  //   "

#define CNG_POS_SLOW          2     // slow change of the position in ReadMinMaxButton() per 20 ms
#define CNG_POS_FAST        200     // fast   "              "                "

#define CNG_SPD_SLOW          1     // slow change of the speed in ReadSpeed()
#define CNG_SPD_FAST         20     // fast   "             "         "

#define MIN_MOVE              1
#define MAX_MOVE            300

#define MIN_MOVE_BUTT         1
#define MAX_MOVE_BUTT       300

#define FLASHBLOCK_TYPE_MINMAX   0xF0
#define FLASHBLOCK_TYPE_SPEED    0xF1
#define FLASHBLOCK_TYPE_POSITION 0xF2

#define MIN_LIMIT_DISTANCE    (10*5)  // [us]/5   minimum distance between lower and upper limit

// A command must be sent as a jump. A steadily changing value, e.g. of a heartbeat LED which is received because
// of a wrong configuration, passes all commands one after another and would start the setup and store wrong values.
// The servo selection is only accepted directly after the value 0 (servo off), 240 only directly after the
// selection value of the selected servo, see isCommandAccepted().
#define MIN_MINMAX_JUMP         5   // 240: additionally at least this far from the previous value (235 -> 240)

#define DISABLE_TIMEOUT           250
#define SAVE_TIMEOUT             2500

#define OptMap(x, in_min, in_max, out_min, out_max) (((long)((x) - (in_min)) * ((out_max) - (out_min))) / ((in_max) - (in_min)) + (out_min))

ServoConfigurator::ServoConfigurator(FlashStorage* pFlashStorage, uint8_t storageOffset, uint8_t numberOfServos, uint8_t pins[])
{
  lastChangeTime = 0;
  lastWipeTime = 0;
  rejectedCommands = 0;
  selections = 0;
  jumpCheck = true;
  selectedServo = NO_SERVO_SEL;
  setupChannel = NO_SERVO_SEL;
  lastAction = eAction::None;
  state = eState::Init;
  buttonMode = eButtonMode::ModeNone;
  limitsCaptured = false;
  currentMinVal = DEF_MIN_SERVO;
  currentMaxVal = DEF_MAX_SERVO;
  this->pFlashStorage = pFlashStorage;
  this->storageOffset = storageOffset;
  this->numberOfServos = numberOfServos;
  FlashBlock fbs;

  uint16_t lowerLimit;
  uint16_t upperLimit;
  uint16_t speed;
  uint16_t position;

  this->pServo = new StatefulServoController*[numberOfServos];
  this->ledValues = new short[numberOfServos];
  for (int i = 0; i < numberOfServos; ++i)
  {
    this->ledValues[i] = -1;
    this->pServo[i] = new StatefulServoController(pins[i], MIN_SERVO, MAX_SERVO, CNG_POS_SLOW, SAVE_TIMEOUT, DISABLE_TIMEOUT);

    // read the min and max position for the servo from flash storage, if not valid use default values
    if (pFlashStorage->getBlock(fbs, FLASHBLOCK_TYPE_MINMAX, storageOffset + i))
    {
      MLLSC_LOG(1, "s%d: limit storage for servo is valid\n", storageOffset+i);
      lowerLimit = fbs.getWord(0);
      upperLimit = fbs.getWord(2);
    }
    else
    {
      MLLSC_LOG(1, "s%d: using default limit values\n", storageOffset+i);
      lowerLimit = DEF_MIN_SERVO;
      upperLimit = DEF_MAX_SERVO;
      // todo error handling
    }

    // read the speed for the servo from flash storage, if not valid use default value
    if (pFlashStorage->getBlock(fbs, FLASHBLOCK_TYPE_SPEED, storageOffset + i))
    {
      speed = fbs.getWord(0);
      MLLSC_LOG(1, "s%d: speed storage is valid\n", storageOffset+i);
    }
    else
    {
      MLLSC_LOG(1, "s%d: using default speed values\n", storageOffset+i);
      speed = (CNG_POS_SLOW + CNG_POS_FAST) / 2;
      // todo error handling
    }

    // read the position for the servo from flash storage, if not valid use default value
    if (pFlashStorage->getBlock(fbs, FLASHBLOCK_TYPE_POSITION, storageOffset + i))
    {
      if (MLLServoConfigurator::LogLevel >= 1) pFlashStorage->dumpMemory(fbs.getAddress(), 8);
      position = fbs.getWord(0);
      MLLSC_LOG(1, "s%d: position storage for is valid\n", storageOffset+i, position);
    }
    else
    {
      MLLSC_LOG(1, "s%d: using default position values\n", storageOffset+i);
      position = (lowerLimit + upperLimit) / 2;
      // todo error handling
    }

    if (lowerLimit < MIN_SERVO || lowerLimit > MAX_SERVO) lowerLimit = DEF_MIN_SERVO;
    if (upperLimit < MIN_SERVO || upperLimit > MAX_SERVO) upperLimit = DEF_MAX_SERVO;
    if (speed > MAX_MOVE) speed = CNG_POS_SLOW;     // 0 is valid, it is the maximum speed (LED PWM 218-222)

    pServo[i]->setLowerLimit(lowerLimit);
    pServo[i]->setUpperLimit(upperLimit);
    pServo[i]->setSpeed(speed);
    pServo[i]->setCurrent(position);

    MLLSC_LOG(1, "s%d: position %d lowerLimit %d upperLimit %d speed %d\n", storageOffset+i,
      pServo[i]->getTarget(), pServo[i]->getLowerLimit(), pServo[i]->getUpperLimit(), pServo[i]->getSpeed());
  }
}

void ServoConfigurator::process(uint8_t ledValue[])
{
  for (uint8_t servoNumber = 0; servoNumber < numberOfServos; servoNumber++)
  {
    processModeServo(servoNumber, ledValue[servoNumber]);
  }
}

//-------------------------------
void ServoConfigurator::changeModeServo(uint8_t servoNumber, eAction action)
//-------------------------------
// Is called once if a different action was detected
{
  switch (action)
  {
    case eAction::Servo0:     //                 (LED PWM 225)
    case eAction::Servo1:     //                 (LED PWM 230)
    case eAction::Servo2:     //                 (LED PWM 235)
    {
      auto newSel = (uint8_t)action - (uint8_t)eAction::Servo0;
      if (newSel < numberOfServos)
      {
        selectedServo = newSel;
        selections++;
        setupChannel = servoNumber;   // like the ATTiny: the servo may be selected by another channel, which has to be able to leave the setup
        MLLSC_LOG(1, "%d servo selected\r\n", storageOffset+selectedServo);
      }
      // without a selected servo all LED values would be ignored in this state
      if (isServoSelected()) state = eState::ServoSel;
      break;
    }

    case eAction::SetMinMax: 
      if (isServoSelected())  // State eState::MinMax  (LED PWM 240)
      {
        state = eState::MinMax;
        currentMinVal = pServo[selectedServo]->getMaximum();  // reset the values
        currentMaxVal = pServo[selectedServo]->getMinimum();  // reset the values
        limitsCaptured = false;
        pServo[selectedServo]->buttonChanged = 0;
        //MLLSC_LOG(1, "s%d: eState::MinMax", storageOffset+i);
        break;
      }

    case eAction::SetSpeed:  // State eState::Speed   (LED PWM 245)
    {
      if (isServoSelected())
      {
        if (state == eState::MinMax || state == eState::MinMaxButtons)
        {
          // in button mode the current position is only a limit if the lower limit has been confirmed before
          if (state == eState::MinMax || buttonMode >= eButtonMode::WaitEndMin) currentMaxVal = pServo[selectedServo]->getTarget();
          saveMinMax(selectedServo);
          pServo[selectedServo]->setTarget(pServo[selectedServo]->getCurrent(), true);
          MLLSC_LOG(1, "s%d: lowerLimit %d upperlimit %d\n", storageOffset+selectedServo, pServo[selectedServo]->getLowerLimit(), pServo[selectedServo]->getUpperLimit());
          state = eState::Speed;
        }
      }
      break;
    }

    case eAction::SetByButton:  // (LED PWM 250)
      MLLSC_LOG(1, "s%d: eAction::SetByButton state %d\n", storageOffset+selectedServo, state);
      if (state == eState::MinMax && isServoSelected())
      {
        state = eState::MinMaxButtons;
        MLLSC_LOG(1, "s%d: new state is MinMaxButtons\n", storageOffset+selectedServo, state);
        currentMinVal = pServo[selectedServo]->getLowerLimit();
        currentMaxVal = pServo[selectedServo]->getUpperLimit();
        buttonMode = eButtonMode::ReadMin;
        pServo[selectedServo]->setTarget(pServo[selectedServo]->getLowerLimit(), true);
      }
      if (state == eState::Speed && isServoSelected())
      {
        state = eState::SpeedButtons;
      }
      else if (state == eState::Init)
      {
        // eState::TerServo (LED PWM 250) is not implemented yet, see processTerServo().
        // Don't enter this state because it would block all servos of this configurator
        MLLSC_LOG(1, "s%d: TerServo is not supported, ignored\n", storageOffset+servoNumber);
      }
      break;

    case eAction::Ok: switch (state)  // Save  (LED PWM 254) not 255 because 255 is not always detected
    {
    case eState::MinMax:
    case eState::MinMaxButtons: saveMinMax(selectedServo);    break;
    case eState::Speed:
    case eState::SpeedButtons:  saveSpeed(selectedServo);     break;
    default:; // Prevent compiler warning
      // no break, continue with the next block
    }

    case eAction::None:
    {
      if (state != eState::Init)
      {
        state = eState::Init;
        MLLSC_LOG(1, "s%d: change to eState::Init\n", storageOffset, state);
        selectedServo = NO_SERVO_SEL;
        setupChannel = NO_SERVO_SEL;
      }
      break;
    }
  }
}

void ServoConfigurator::housekeepingTasks(uint8_t servoNumber)
{
  if (pServo[servoNumber]->shouldSavePosition())
  {
    savePosition(servoNumber);
    pServo[servoNumber]->resetSavePosition();
  }
  if (pServo[servoNumber]->shouldAutomaticallyDisable())
  {
    pServo[servoNumber]->disable();
  }
} 

void ServoConfigurator::processModeServo(uint8_t servoNumber, uint8_t ledValue)
{
  if (ledValues[servoNumber] == ledValue)
  {
    // LED Value didn't change
    if (state == eState::Init || state == eState::ServoSel)
    {
      housekeepingTasks(servoNumber);
    }
    else if ((state == eState::Speed || state == eState::SpeedButtons) && setupChannel == servoNumber)
    {
      wipe(); // The servo keeps wiping even if the LED value stays the same
    }
    return; 
  }
  short previousValue = ledValues[servoNumber];
  ledValues[servoNumber] = ledValue;

  if (state == eState::Init || setupChannel == servoNumber)
  {
    eAction action = ledValueToAction(ledValue); // 0=0, 1-222=-1, 223-227=1, 228-232=2, 233-237=3, 238-242=4, 243-247=5, 248-252=6, 253-255=7
    //if (((int8_t)action)>1) MLLSC_LOG(1, "s%d: ProcModeServer: state %d LED_pwm %d Action %d\r\n", storageOffset+servoNumber, state, ledValue, action);
    MLLSC_LOG(1, "s%d: ProcModeServer: state %d LED_pwm %d Action %d\r\n", storageOffset + servoNumber, state, ledValue, action);

    if (action != eAction::Invalid && action != lastAction && isCommandAccepted(servoNumber, action, previousValue, ledValue))
    {
      if (isServoSelected()) MLLSC_LOG(1, "s%d: Action %d\n", storageOffset+servoNumber, action); // Debug
      lastAction = action;
      changeModeServo(servoNumber, action);
    }
    else
    {
      switch (state)
      {
      case eState::Init:          controlServo(ledValue, servoNumber, true);   break;// The selected servo is controlled
      case eState::ServoSel:      controlServo(ledValue, selectedServo, true); break;// The selected servo is controlled
      case eState::MinMax:
      case eState::MinMaxButtons: readMinMax(ledValue);                        break;
      case eState::Speed:
      case eState::SpeedButtons:  readSpeed(ledValue);                         break;
      case eState::TerServo:      processTerServo(ledValue);                   break;
      default: break;
      }
    }
    if (isServoSelected()) pServo[selectedServo]->lastLedValue = ledValue;
  }
}

//----------------------------------------------------------------------
bool ServoConfigurator::isCommandAccepted(uint8_t servoNumber, eAction action, short previousValue, uint8_t ledValue)
//----------------------------------------------------------------------
// The configurators (Excel, MobaLedLib Studio) send 0, then jump directly to the servo selection and from there
// to 240. A steadily rising or falling value, e.g. of a heartbeat LED, never reaches 0 directly before a selection
// and reaches 240 from the neighbouring command. Such a selection or 240 is ignored like any value above 220,
// so the setup can't be started by it. The other commands only have an effect after these two.
// 0 itself can't be required before the other commands: it cancels the setup (eAction::None).
{
  if (!jumpCheck) return true;         // switched off by setJumpCheck(false)
  bool accepted = true;
  switch (action)
  {
  case eAction::Servo0:
  case eAction::Servo1:
  case eAction::Servo2:
    accepted = previousValue == 0;     // also not as the first value after the start (previousValue -1)
    break;
  case eAction::SetMinMax:             // directly after the selection value of the selected servo (also not after 245)
    accepted = previousValue >= 0 && isServoSelected()
            && (uint8_t)ledValueToAction((uint8_t)previousValue) == (uint8_t)eAction::Servo0 + selectedServo
            && abs(ledValue - previousValue) >= MIN_MINMAX_JUMP;
    break;
  default:
    break;
  }
  if (!accepted)
  {
    rejectedCommands++;
    MLLSC_LOG(1, "s%d: LED value %d after %d isn't a command, ignored\n", storageOffset + servoNumber, ledValue, previousValue);
  }
  return accepted;
}

uint32_t ServoConfigurator::getRejectedCommands() const
{
  return rejectedCommands;
}

uint32_t ServoConfigurator::getSelections() const
{
  return selections;
}

void ServoConfigurator::setJumpCheck(bool enabled)
{
  jumpCheck = enabled;
}

bool ServoConfigurator::isJumpCheckEnabled() const
{
  return jumpCheck;
}

//----------------------------------------------------------------------
void ServoConfigurator::controlServo(uint8_t ledValue, uint8_t servoNumber, bool limitRange)
//----------------------------------------------------------------------
{
  //if (servoNumber==0) MLLSC_LOG(1, "s%d: Control_Servo value %d\n", storageOffset+servoNumber, ledValue);
  MLLSC_LOG(1, "s%d: Control_Servo value %d\n", storageOffset+servoNumber, ledValue);
  if (ledValue == 0)
  {
    pServo[servoNumber]->disable();
  }
  else
  {
    if (ledValue <= SERVO_MAX_VALUE)
    {
      // 22.03.2206: for ATTiny compatibility the range is limited to 10-210 
      if (ledValue < SERVO_MIN_VALUE_TINY) ledValue = SERVO_MIN_VALUE_TINY; 
      else if (ledValue > SERVO_MAX_VALUE_TINY) ledValue = SERVO_MAX_VALUE_TINY;

      uint16_t val;
      if (limitRange)
      {
        uint8_t tmpledValue = ledValue; // pServo[servoNumber]->isInverted() ? SERVO_MAX_VALUE - ledValue + 1 : ledValue;
        val = map(tmpledValue, SERVO_MIN_VALUE_TINY, SERVO_MAX_VALUE_TINY, pServo[servoNumber]->getLowerLimit(), pServo[servoNumber]->getUpperLimit());
      }
      else
      {
        val = map(ledValue, SERVO_MIN_VALUE_TINY, SERVO_MAX_VALUE_TINY, pServo[servoNumber]->getMinimum(), pServo[servoNumber]->getMaximum());
      }

      MLLSC_LOG(1, "s%d: controlServo new value %d previous %d\n", storageOffset + servoNumber, val, pServo[servoNumber]->getTarget());
      if (val != pServo[servoNumber]->getTarget())
      {
        MLLSC_LOG(1, "s%d: controlServo value %d mapped to %d, previous %d\n", storageOffset + servoNumber, ledValue, val, pServo[servoNumber]->getTarget());
        pServo[servoNumber]->setTarget(val, limitRange);                     // 1 - 220
      }
    }
  }

  housekeepingTasks(servoNumber);
}


//-------------------------------------------------------------------------------------------------------------------
eButton ServoConfigurator::processUpDownButtons(uint8_t LED_pwm, int& val, int min, int max, uint16_t minStep, uint16_t maxStep)
//-------------------------------------------------------------------------------------------------------------------
// Change Val with "buttons" (LED_pwm) in the range of 1..100..200
// 0       = Noting    return  0
// 1-95    = Dec Val   return -1
// 100     = Nothing   return  0
// 105-200 = Inc Val   return  1
// 205     = Button 1  return  2
// 210-220 = Nothing   return  3
// 225-255 = Nothing   return  4
{
  eButton res;
  if (LED_pwm < 1) return eButton::None;
  else if (LED_pwm <= 95 + 2) { res = eButton::Dec; val -= OptMap(LED_pwm, 1, 95, maxStep, minStep); }
  else if (LED_pwm <= 100 + 2) return eButton::None;
  else if (LED_pwm <= 200 + 2) { res = eButton::Inc; val += OptMap(LED_pwm, 105, 200, minStep, maxStep); }
  else if (LED_pwm <= 205 + 2) return eButton::Button1;
  else if (LED_pwm <= 220 + 2) return eButton::Nothing1;
  else                         return eButton::Save;

  val = constrain(val, min, max);
  return  res;
}

//---------------------
void ServoConfigurator::readMinMaxButton(uint8_t ledValue)
//---------------------
// Move the servo with some "Buttons" and store the MinMax values
{
  int current = pServo[selectedServo]->getTarget();
  if (pServo[selectedServo]->lastLedValue == ledValue)
  {
    return;
  }
  eButton button = processUpDownButtons(ledValue, current, MIN_SERVO, MAX_SERVO, CNG_POS_SLOW, CNG_POS_FAST);

  if (pServo[selectedServo]->getTarget() != current)
  {
    MLLSC_LOG(1, "s%d: value before %d, now %d\n", storageOffset+selectedServo, pServo[selectedServo]->getTarget(), current);
    pServo[selectedServo]->setTarget(current, false, true);  // todo move the servo with full speed
  }

  // 0/100=Nothing, ret 0; 1-95=Dec Val, ret -1; 105-200=Inc Val, ret 1, 205=Button1, ret 2,
  // 210-220=Noting, ret 3; 225-255=Noting, ret 4
  if (!(button == 1 || button == -1)) // 0, 100, > 200
  {
    if (!pServo[selectedServo]->isMoving()) pServo[selectedServo]->disable();
  }

  if (button == 1 || button == -1) pServo[selectedServo]->buttonChanged = 1;

  if (button == 2) // 205
  { // Button 1 pressed
    MLLSC_LOG(1, "s%d: button pressed, buttonMode = %d\n", storageOffset+selectedServo, buttonMode);
      switch (buttonMode)
      {
      case eButtonMode::ReadMin:
          currentMinVal = current;
          buttonMode= eButtonMode::WaitEndMin;
          pServo[selectedServo]->setTarget(pServo[selectedServo]->getUpperLimit(), false);
          break;

      case eButtonMode::ReadMax:
          currentMaxVal = current;
          buttonMode = eButtonMode::WaitEndMax;
          break;
      }
      pServo[selectedServo]->buttonChanged = 0;
  }
  else 
  { // Button released or other PWM signal
    if (buttonMode == eButtonMode::WaitEndMin)
    {
      buttonMode = eButtonMode::ReadMax;
    }
    else if (buttonMode >= eButtonMode::ReadMax && button == eButton::Save) // res == 4: PWM 225 - 255
    {
        currentMaxVal = current;
        saveMinMax(selectedServo);
        MLLSC_LOG(1, "s%d: limit setting ends\n", storageOffset+selectedServo); // Debug
    }
  }
}

//---------------
void ServoConfigurator::readMinMax(uint8_t ledValue)
//---------------
// Two different ways to set the min/max positions
// - A "button" mode where the position is inc/dec with a LED PWM number in the range of 1-95: Dec, 105-200: Inc
//   The Min / Max values are stored if the PWM value 205 is received
// - A absolute mode where the Min and Max values are set with LED PWM values in the range of 1 to 220
{
  if (state == eState::MinMaxButtons)
  {
    readMinMaxButton(ledValue);
  }
  else 
  {
    controlServo(ledValue, selectedServo, false); // The selected servo is controlled
    auto target = pServo[selectedServo]->getTarget();
    if (target != 0)
    {
      limitsCaptured = true;
      if (target < currentMinVal) currentMinVal = target;
      if (target > currentMaxVal) currentMaxVal = target;
    }
  }
}


//--------------
void ServoConfigurator::wipe()
//--------------
// Moves the selected servo between its limits. Is called in the speed states
// with every process() cycle, also if the LED value didn't change
{
  StatefulServoController* pCurrent = pServo[selectedServo];
  uint32_t t = millis();
  if (!pCurrent->isMoving())
  {
    if (t - lastWipeTime > 500) // 500 ms pause at the end
    {
      if (pCurrent->getTarget()== pCurrent->getUpperLimit()) pCurrent->setTarget(pCurrent->getLowerLimit(), true);
      else
      {
        //MLLSC_LOG(1, "Wipe offset %d pin %d Ch %d to %d\n", storageOffset, pCurrent->getPin(), selectedServo, pCurrent->getUpperLimit());
        pCurrent->setTarget(pCurrent->getUpperLimit(), true);
      }
      if (pCurrent->getSpeed() == 0) lastWipeTime = t; // At maximal speed the LastWipeT is not set below
                                                  // => The waiting time is reduced by the moving duration
    }                                             //    No pause if the servo is slow and the travel distance high
  }
  else lastWipeTime = t; // Is not called if Sel_p->Move_Inc == 0
}

//--------------
void ServoConfigurator::readSpeed(uint8_t ledValue)
//--------------
{
  wipe();
  StatefulServoController* pCurrent = pServo[selectedServo];
  uint32_t t = millis();

  // Change the speed
  if (state == eState::SpeedButtons)
  {
    if (t - lastChangeTime > 200) // Don't change the speed to fast
    {
      int speed = pCurrent->getSpeed();
      auto eButton = processUpDownButtons(ledValue, speed, MIN_MOVE_BUTT, MAX_MOVE_BUTT, CNG_SPD_SLOW, CNG_SPD_FAST);
      //MLLSC_LOG(1, "speed change button %d speed %d led %d\r\n", eButton, speed, ledValue);
      if (eButton::None != eButton)
      {
        lastChangeTime = t;
        pCurrent->setSpeed(speed);
        MLLSC_LOG(1, "s%d: new speed %d\n", storageOffset+selectedServo, speed); // Debug
      }
    }
  }
  else 
  {
    if (ledValue > 0)
    {
      if (ledValue < 218)
      {
        pCurrent->setSpeed(ledValueToSpeed(ledValue));
      }
      else
      {
        if (ledValue < 223) pCurrent->setSpeed(0);;      // Maximal Speed
      }
    }
  }
}

//----------------------------------
void ServoConfigurator::processTerServo(uint8_t ledValue)
//----------------------------------
// Control all servos with one LED PWM channel.
// The PWM values are coded ternary.
// Servo values:
//  0 = Disable Servo signal
//  1 = Minimal Position  (L)   (Left and right may be swapped depending on the servo)
//  2 = Maximal Position  (R)
//
// PWM Values in the range form 35 to 165 are used:
//
// PWM   Servo A Servo B Servo C                   (L,R could be swapped depending of the servo type)
// ~~~   ~~~~~~~ ~~~~~~~ ~~~~~~~
// 35    off     off     off
// 40    L       off     off
// 45    R       off     off
// 50    off     L       off
// 55    L       L       off
// 60    R       L       off
// 65    off     R       off
// 70    L       R       off
// 75    R       R       off
// 80    off     off     L
// 85    L       off     L
// 90    R       off     L
// 95    off     L       L
// 100   L       L       L
// 105   R       L       L
// 110   off     R       L
// 115   L       R       L
// 120   R       R       L
// 125   off     off     R
// 130   L       off     R
// 135   R       off     R
// 140   off     L       R
// 145   L       L       R
// 150   R       L       R
// 155   off     R       R
// 160   L       R       R
// 165   R       R       R
{

  MLLSC_LOG(1, "TerServo"); // Debug

  /*
  if (LED_pwm < 33 || LED_pwm > 167) LED_pwm = 35; // All Servos are unchanged

  uint8_t v = (LED_pwm - 35 + 2) / 5; // -35 = Offset, +2 in case the signal is two points smaller then expected (Valid range 35 => 33 - 37)
  Channel_Data_t* lcp = &Channel_Data[0];
  for (uint8_t i = 0; i < 3; i++, lcp++)
  {
    uint8_t Servo = v % 3;
    uint8_t Ctl_LED_pwm;
    switch (Servo)
    {
    case 0:  Ctl_LED_pwm = 0;   break; // Disable the servo
    case 1:  Ctl_LED_pwm = 1;   break; // MinVal
    default: Ctl_LED_pwm = 220;        // MaxVal
    }
    Control_Servo(Ctl_LED_pwm, i, 1);
    v /= 3;

    if (do_print) Print_(Servo); // Debug (Doesn't use memory if DEBUG_TERSERVO is not defined)
  }
  if (do_print) Println(F(""));  // Debug
  */
}


// -------------------- various helper functions to convert ledValue --------------------
eAction ServoConfigurator::ledValueToAction(uint8_t value)
//-----------------------------
//       0 = 0
//   1-222 =-1
// 223-227 = 1 \              Servo 0
// 228-232 = 2  Select servo  Servo 1
// 233-237 = 3 /              Servo 2
// 238-242 = 4  Set Min_Max
// 243-247 = 5  Set Speed
// 248-252 = 6  Set By_Button
// 253-255 = 7  Ok
//
{
  if (value == 0)   return eAction::None;
  if (value < 223) return eAction::Invalid;
  return static_cast<eAction>OptMap(value, 223, 253, 1, 7);
}

inline int16_t ServoConfigurator::ledValueToSpeed(uint8_t value)
{
  return OptMap(value, 2, 220, MIN_MOVE, MAX_MOVE);
}


// --------------------- getters ---------------------

bool ServoConfigurator::isServoSelected() const
{
  return selectedServo < numberOfServos;
}

bool ServoConfigurator::isInSetup() const
{
  return state == eState::MinMax || state == eState::MinMaxButtons || state == eState::Speed || state == eState::SpeedButtons;
}

bool ServoConfigurator::isMoving() const
{
  if (!isServoSelected()) return false;
  return pServo[selectedServo]->isMoving();
}

float ServoConfigurator::getPercentage() const
{
  if (!isServoSelected()) return 0;
  if (state == eState::Speed || state == eState::SpeedButtons)
  {
    uint16_t current = pServo[selectedServo]->getSpeed();
    // return the percent of speed between min and max
    float speedPercent = ((current - MIN_MOVE) * 100);
    speedPercent = speedPercent / (MAX_MOVE - MIN_MOVE);
    //MLLSC_LOG(1, "s%d: getPercentage: current %d min %d max %d speedPercent %f\n", storageOffset+selectedServo, current, MIN_MOVE, MAX_MOVE, speedPercent);
    return speedPercent / 100;
  }

  uint16_t current = pServo[selectedServo]->getCurrent();
  // return the percent of current between min and max
  float posPercent = ((current - pServo[selectedServo]->getMinimum()) * 100);
  posPercent  = posPercent / (pServo[selectedServo]->getMaximum() - pServo[selectedServo]->getMinimum());
  //MLLSC_LOG(1, "s%d: getPosition: current %d min %d max %d posPercent %f\n", storageOffset+selectedServo, current, pServo[selectedServo]->getMinimum(), pServo[selectedServo]->getMaximum(), posPercent);
  return posPercent / 100;
}

// --------------------- save to flash ---------------------
void ServoConfigurator::savePosition(uint8_t servoNumber)
//-----------------------------------
{
  if (servoNumber >= numberOfServos) return;
  auto val = pServo[servoNumber]->getCurrent();

  FlashWriteBlock fwb(FLASHBLOCK_TYPE_POSITION, storageOffset + servoNumber);
  fwb.setWord(val, 0);
  if (!pFlashStorage->write(&fwb))
  {
    MLLSC_LOG(1, "s%d: error saving position %d\n", storageOffset+servoNumber, val);
    // todo error handling
  }
  else
  {
    MLLSC_LOG(1, "s%d: position %d saved\n", storageOffset+servoNumber, val);
  }
}

bool ServoConfigurator::areLimitsValid() const
{
  if (state == eState::MinMax && !limitsCaptured) return false;   // servo wasn't moved, only start values available
  return abs(currentMaxVal - currentMinVal) >= MIN_LIMIT_DISTANCE; // upper < lower is allowed, inverts the direction
}

void ServoConfigurator::saveMinMax(uint8_t servoNumber)
{
  if (servoNumber >= numberOfServos) return;
  if (!areLimitsValid())
  {
    MLLSC_LOG(1, "s%d: limits min=%d max=%d are not valid, keep previous limits\n", storageOffset+servoNumber, currentMinVal, currentMaxVal);
    return;
  }

  pServo[servoNumber]->setLowerLimit(currentMinVal);
  pServo[servoNumber]->setUpperLimit(currentMaxVal);

  FlashWriteBlock fwb(FLASHBLOCK_TYPE_MINMAX, storageOffset + servoNumber);
  fwb.setWord(currentMinVal, 0);
  fwb.setWord(currentMaxVal, 2);
  if (!pFlashStorage->write(&fwb))
  {
    MLLSC_LOG(1, "s%d: error saving limits min=%d max=%d\n",
      storageOffset+servoNumber, pServo[servoNumber]->getLowerLimit(), pServo[servoNumber]->getUpperLimit());
    // todo error handling
  }
  else
  {
    MLLSC_LOG(1, "s%d: limits min=%d max=%d saved\n",
      storageOffset+servoNumber, pServo[servoNumber]->getLowerLimit(), pServo[servoNumber]->getUpperLimit());
  }
}

void ServoConfigurator::saveSpeed(uint8_t servoNumber)
//--------------
{

  if (servoNumber >= numberOfServos) return;
  auto val = pServo[servoNumber]->getSpeed();

  FlashWriteBlock fwb(FLASHBLOCK_TYPE_SPEED, storageOffset + servoNumber);
  fwb.setWord(val, 0);
  if (!pFlashStorage->write(&fwb))
  {
    MLLSC_LOG(1, "s%d: error saving speed %d\n", storageOffset+servoNumber, val);
    // todo error handling
  }
  else
  {
    MLLSC_LOG(1, "s%d: speed %d saved\n", storageOffset+servoNumber, val);
  }
}
