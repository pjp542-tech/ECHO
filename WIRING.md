# Wiring 

How to setup the hardware for the ECHO project on a NUCLEO-G431KB. 

## Pin table

| Board pin | Used for |
|---|---|
| A0 (PA0) | shared ADC sensor |
| D1 (PA9) | 1 kΩ reference resistor |
| D2 (PA12) | 10 kΩ reference resistor |
| D6 (PB6) | 100 kΩ reference resistor |
| D0 (PA10) | 1 MΩ reference resistor |

TODO Salah, fill in which pins you use.

## Capacitance meter

Pick one breadboard row as the test node and wire it to `A0`. Connect one end of each reference resistor to the test node and the other end to its pin: the 1 kΩ to `D1`, the 10 kΩ to `D2`, the 100 kΩ to `D6` and the 1 MΩ to `D0`. The capacitor goes between the test node and GND.

Each resistor must be on its own pin, as the code uses their exact values. Connect electrolytic capacitors with + to the test node, and discharge them before connecting.

## Resistance meter 

TODO Salah

## Diode meter

Use a floating, unpowered diode between terminals A and B. The pin assignments
below supersede the GPIO labels in the original diode schematic.

| Connection | NUCLEO-G431KB pin |
|---|---|
| Drive A through R1 (1 kOhm) to terminal A | D9 (PA8) |
| Sense terminal A directly | D3 (PB0, ADC1_IN15) |
| Drive B through R2 (1 kOhm) to terminal B | D10 (PA11) |
| Sense terminal B directly | A0 (PA0, ADC1_IN1), shared R/C test node |

Leave the R/C socket empty during a diode test and remove the diode before
measuring R or C. Both diode drives go high impedance when diode mode exits.
A good diode displays its anode-to-cathode direction, forward drop and current
estimated from the nominal 3.30 V supply and 2 kOhm series path. Drops below
0.10 V in both directions indicate a short. Drops above 2.95 V in both
directions appear open, including LEDs beyond the available test voltage.

## Buttons

TODO Salah

## LCD

TODO Salah

## Inductance

TODO Treya

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| Capacitance always "too large" | A0 is not connected to the test node |
| Readings jump around randomly | The sense wire is on the wrong pin |
| One range reads wrong | A resistor is on the wrong pin |
