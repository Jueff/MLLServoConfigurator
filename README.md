# MLLServoConfigurator

## English

(deutsche Bescheibung weiter unten)

### Summary
MLLServoConfigurator is an Arduino/Pico library for controlling and configuring up to three servo channels. ServoConfigurator implements a state machine for configuring up to three servo channels. It translates LED PWM signals into control commands, allows setting min/max limits, speed, and positions, and stores them persistently in flash memory. The class uses StatefulServoController instances for individual servo management and expects regular calls to process() for updates.

The ServoController class manages a single servo motor using PWM on a specified pin. It handles target and current positions, speed limiting, minimum and maximum bounds, and optional inversion. The class supports smooth movement towards target positions, disabling the PWM signal, and manages multiple instances via a linked list. Servo positions are updated periodically using a timer callback.

### Main files / dependencies
- Dependencies: `RP2040_PWM`, `PicoFlashStorage`

### Contact / Reference
- Project-Repo: `https://github.com/Jueff/MLLServoConfigurator`

---

## Deutsch

### Kurzfassung
MLLServoConfigurator ist eine Arduino/Pico-Bibliothek zur Steuerung und Konfiguration von bis zu drei Servo-Kanälen. Sie realisiert eine Zustandsmaschine zur Konfiguration von bis zu drei Servo-Kanälen. Sie übersetzt LED-PWM-Signale in Steuerbefehle, ermöglicht die Einstellung von Min/Max-Grenzen, Geschwindigkeit und Positionen, und speichert diese persistent im Flash-Speicher. Die Klasse nutzt StatefulServoController-Instanzen für die individuelle Servo-Verwaltung und erwartet regelmäßige Aufrufe von process() zur Aktualisierung.

Die ServoController-Klasse verwaltet einen einzelnen Servo-Motor über PWM auf einem spezifizierten Pin. Sie handhabt Ziel- und aktuelle Positionen, Geschwindigkeitsbegrenzung, Minimum- und Maximum-Grenzen sowie optionale Inversion. Die Klasse unterstützt weiche Bewegung zu Zielpositionen, Deaktivierung des PWM-Signals und Verwaltung mehrerer Instanzen über eine verkettete Liste. Servo-Positionen werden periodisch über einen Timer-Callback aktualisiert.

### Wesentliche Dateien / Abhängigkeiten
- Abhängigkeiten: `RP2040_PWM`, `PicoFlashStorage` 

### Kontakt / Referenz
- Projekt-Repo: `https://github.com/Jueff/MLLServoConfigurator`

## Release Notes

### Version 1.3.1

#### English
- A servo doesn't ignore a value any longer if the movement to it was interrupted or if the value was replaced before the movement started.
- A servo reaches its target also if it was switched off by 0 immediately before the last step was output.
- The stored maximum speed (LED value 218-222) is also used after a restart. **Please note:** servos with this setting really move that fast after the update, before they used the lowest speed after each restart.
- Limits are checked before they are stored, unusable limits are ignored and the previous ones are kept. The last position is used as upper limit, so set the lower position first.
- LED value 250 without a selected servo and the selection of a servo which doesn't exist don't block the other servos any longer.
- If a servo is selected by the channel of another servo, this channel controls the setup, like the ATTiny does. Before, the servos of this LED could stay blocked.
- No crash if a servo is created while the timer is running.
- Interface and stored data are compatible with 1.3.0.

#### Deutsch
- Ein Servo ignoriert einen Wert nicht mehr, wenn die Bewegung dorthin abgebrochen oder der Wert vor Beginn der Bewegung ersetzt wurde.
- Ein Servo erreicht sein Ziel auch dann, wenn er unmittelbar vor der Ausgabe des letzten Schritts durch 0 abgeschaltet wurde.
- Die gespeicherte höchste Geschwindigkeit (LED-Wert 218-222) gilt auch nach einem Neustart. **Achtung:** Servos mit dieser Einstellung bewegen sich nach dem Update tatsächlich so schnell, vorher liefen sie nach jedem Neustart mit der langsamsten Geschwindigkeit.
- Grenzwerte werden vor dem Speichern geprüft, unbrauchbare werden verworfen und die bisherigen bleiben erhalten. Die letzte Position gilt als oberer Grenzwert, daher zuerst die untere Position einstellen.
- LED-Wert 250 ohne ausgewählten Servo und die Auswahl eines nicht vorhandenen Servos blockieren die anderen Servos nicht mehr.
- Wählt der Kanal eines anderen Servos einen Servo aus, steuert dieser Kanal das Setup, wie beim ATTiny. Bisher konnten die Servos dieser LED dabei blockiert bleiben.
- Kein Absturz mehr, wenn ein Servo bei laufendem Timer angelegt wird.
- Schnittstelle und gespeicherte Daten sind kompatibel zu 1.3.0.

### Version 1.3.0

#### English
- While the speed is set, the servo also moves between its limits if the LED value doesn't change.
- Limits and speed read from flash are checked.

#### Deutsch
- Beim Einstellen der Geschwindigkeit bewegt sich der Servo auch bei gleichbleibendem LED-Wert zwischen den Grenzwerten.
- Aus dem Flash gelesene Grenzwerte und Geschwindigkeiten werden geprüft.

### Version 1.2.0

#### English
- `ServoConfigurator` now supports runtime-sized servo channel arrays based on `numberOfServos` (instead of fixed compile-time arrays).
- Clarified command/value interpretation for setup mode:
  - `0` => `None` (returns configurator to `Init`)
  - `223..255` => setup actions (`Servo0..Ok`)
  - `1..222` => normal control range
- Internal state-machine behavior in selection/setup flow was cleaned up for more predictable servo selection handling.

#### Deutsch
- Paket-Metadaten auf `1.2.0` aktualisiert (`library.properties` und `library.json`).
- `ServoConfigurator` unterstützt jetzt zur Laufzeit dimensionierte Servo-Kanal-Arrays basierend auf `numberOfServos` (statt fest verdrahteter Compile-Time-Arrays).
- Auswertung von Befehls-/Wertebereichen für den Setup-Modus präzisiert:
  - `0` => `None` (setzt den Configurator auf `Init` zurück)
  - `223..255` => Setup-Aktionen (`Servo0..Ok`)
  - `1..222` => normaler Steuerbereich
- Internes Verhalten der Zustandsmaschine im Selektions-/Setup-Ablauf bereinigt, um die Servo-Selektion vorhersagbarer zu machen.
