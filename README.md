# Mine Safety System

Short demo project for a mine safety monitoring system using Arduino-compatible nodes.

## Summary
This repository contains two Arduino sketches for a simple mine safety system: a ground node and an upper (central) node. The sketches are in the `V1/` folder.

## Contents
- `V1/GroundNodeV1.ino` — firmware for the ground sensor node.
- `V1/UpperNodeV1.ino` — firmware for the upper/central node.

## Requirements
- Arduino IDE (or PlatformIO)
- Compatible microcontrollers (e.g., Arduino Uno, Nano, or ESP boards depending on your hardware)

## Quick Usage
1. Open the appropriate sketch in the Arduino IDE: `V1/GroundNodeV1.ino` or `V1/UpperNodeV1.ino`.
2. Select the correct board and serial port.
3. Upload the sketch.

## Hardware & Wiring
This README provides a brief overview; consult the source comments for specifics.
- Ground node: attach sensors (gas, temperature, vibration, etc.) to analog/digital pins as referenced in the sketch.
- Upper node: connect radio/communication module and power as shown in the sketch comments.

## License
See the repository `LICENSE` file for license terms.

## Next Steps
- Review the sketches and update pin mappings to match your hardware.
- Tell me if you want a wiring diagram or expanded README sections (install, troubleshooting, BOM).
