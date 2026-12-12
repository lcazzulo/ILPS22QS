"""Minimal I2C driver for the TI TMP117 temperature sensor."""

from smbus2 import SMBus

DEFAULT_ADDRESS = 0x48  # 0x48-0x4B depending on how ADD0 is wired

TEMP_RESULT = 0x00
CONFIGURATION = 0x01
DEVICE_ID = 0x0F
DEVICE_ID_VALUE = 0x117  # bits 11:0; bits 15:12 are the revision

# Continuous conversion (MOD=00), 1 s cycle (CONV=100), 8 averages (AVG=01).
CONFIG_CONTINUOUS_1S_AVG8 = 0x0220

RESOLUTION = 0.0078125  # degC per LSB
NOT_READY = -32768  # reset value of TEMP_RESULT before the first conversion


class TMP117Error(RuntimeError):
    pass


class TMP117:
    def __init__(self, bus: int = 1, address: int = DEFAULT_ADDRESS):
        self.address = address
        self._bus = SMBus(bus)
        dev_id = self._read_u16(DEVICE_ID) & 0x0FFF
        if dev_id != DEVICE_ID_VALUE:
            raise TMP117Error(f"unexpected device ID 0x{dev_id:03x} (expected 0x{DEVICE_ID_VALUE:03x})")
        self._write_u16(CONFIGURATION, CONFIG_CONTINUOUS_1S_AVG8)

    # The TMP117 uses big-endian 16-bit registers; SMBus word access is little-endian.
    def _read_u16(self, reg: int) -> int:
        hi, lo = self._bus.read_i2c_block_data(self.address, reg, 2)
        return (hi << 8) | lo

    def _write_u16(self, reg: int, value: int) -> None:
        self._bus.write_i2c_block_data(self.address, reg, [(value >> 8) & 0xFF, value & 0xFF])

    def read(self) -> float:
        """Return the latest temperature in degC."""
        raw = self._read_u16(TEMP_RESULT)
        if raw & 0x8000:
            raw -= 1 << 16
        if raw == NOT_READY:
            raise TMP117Error("no conversion completed yet")
        return raw * RESOLUTION

    def close(self) -> None:
        self._bus.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


if __name__ == "__main__":
    import time

    with TMP117(address=0x4A) as sensor:
        time.sleep(1.1)  # let the first averaged conversion finish
        print(f"temperature={sensor.read():.3f} C")
