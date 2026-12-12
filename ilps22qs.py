"""Minimal I2C driver for the ST ILPS22QS pressure/temperature sensor.

Register map from datasheet DS13431 Rev 4.
"""

import time

from smbus2 import SMBus

DEFAULT_ADDRESS = 0x5C

WHO_AM_I = 0x0F
WHO_AM_I_VALUE = 0xB4
CTRL_REG1 = 0x10
CTRL_REG2 = 0x11
STATUS = 0x27
PRESS_OUT_XL = 0x28  # followed by PRESS_OUT_L, PRESS_OUT_H, TEMP_OUT_L, TEMP_OUT_H

CTRL2_SWRESET = 0x04
CTRL2_ONESHOT = 0x01
STATUS_P_DA = 0x01
STATUS_T_DA = 0x02

# AVG[2:0] in CTRL_REG1: number of internal samples averaged per measurement.
AVG_CODES = {4: 0b000, 8: 0b001, 16: 0b010, 32: 0b011, 64: 0b100, 128: 0b101, 512: 0b111}

PRESSURE_SENSITIVITY = 4096.0  # LSB/hPa, FS_MODE = 0 (full scale up to 1260 hPa)
TEMPERATURE_SENSITIVITY = 100.0  # LSB/degC


class ILPS22QSError(RuntimeError):
    pass


class ILPS22QS:
    def __init__(self, bus: int = 1, address: int = DEFAULT_ADDRESS, averaging: int = 64):
        if averaging not in AVG_CODES:
            raise ValueError(f"averaging must be one of {sorted(AVG_CODES)}")
        self.address = address
        self.averaging = averaging
        self._bus = SMBus(bus)
        self._init_device()

    def _init_device(self) -> None:
        who = self._bus.read_byte_data(self.address, WHO_AM_I)
        if who != WHO_AM_I_VALUE:
            raise ILPS22QSError(f"unexpected WHO_AM_I 0x{who:02x} (expected 0x{WHO_AM_I_VALUE:02x})")

        self._bus.write_byte_data(self.address, CTRL_REG2, CTRL2_SWRESET)
        deadline = time.monotonic() + 0.1
        while self._bus.read_byte_data(self.address, CTRL_REG2) & CTRL2_SWRESET:
            if time.monotonic() > deadline:
                raise ILPS22QSError("software reset did not complete")
            time.sleep(0.005)

        # ODR = 0000 (power-down / one-shot), chosen averaging.
        self._bus.write_byte_data(self.address, CTRL_REG1, AVG_CODES[self.averaging])

    def read(self, timeout: float = 1.0) -> tuple[float, float]:
        """Trigger a one-shot measurement and return (pressure_hPa, temperature_C)."""
        ctrl2 = self._bus.read_byte_data(self.address, CTRL_REG2)
        self._bus.write_byte_data(self.address, CTRL_REG2, ctrl2 | CTRL2_ONESHOT)

        deadline = time.monotonic() + timeout
        ready = STATUS_P_DA | STATUS_T_DA
        while (self._bus.read_byte_data(self.address, STATUS) & ready) != ready:
            if time.monotonic() > deadline:
                raise ILPS22QSError("timeout waiting for measurement")
            time.sleep(0.01)

        data = self._bus.read_i2c_block_data(self.address, PRESS_OUT_XL, 5)

        raw_p = data[0] | (data[1] << 8) | (data[2] << 16)
        if raw_p & 0x800000:
            raw_p -= 1 << 24
        raw_t = data[3] | (data[4] << 8)
        if raw_t & 0x8000:
            raw_t -= 1 << 16

        return raw_p / PRESSURE_SENSITIVITY, raw_t / TEMPERATURE_SENSITIVITY

    def close(self) -> None:
        self._bus.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


if __name__ == "__main__":
    with ILPS22QS() as sensor:
        p, t = sensor.read()
        print(f"pressure={p:.2f} hPa temperature={t:.2f} C")
