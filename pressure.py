"""Sea-level pressure reduction and pressure tendency (trend) tracking."""

import json
import logging
import os
import time
from collections import deque

log = logging.getLogger(__name__)


def sea_level_pressure(pressure_hpa: float, altitude_m: float, temperature_c: float) -> float:
    """Reduce station pressure to mean sea level (hypsometric formula, standard lapse rate)."""
    lapse = 0.0065 * altitude_m
    return pressure_hpa * (1 - lapse / (temperature_c + lapse + 273.15)) ** -5.257


class PressureHistory:
    """Keeps recent pressure samples and computes the change over a time window.

    Samples are persisted to a JSON file (at most every `save_every` seconds) so the
    trend survives service restarts without writing to the SD card on every reading.
    """

    def __init__(self, path: str, window_s: float = 3 * 3600, average_s: float = 300, save_every: float = 600):
        self.path = path
        self.window_s = window_s
        self.average_s = average_s
        self.save_every = save_every
        self._samples: deque[tuple[float, float]] = deque()
        self._last_save = time.time()
        self._load()

    def _load(self) -> None:
        try:
            with open(self.path) as f:
                data = json.load(f)
        except FileNotFoundError:
            return
        except (OSError, ValueError) as e:
            log.warning("ignoring unreadable pressure history %s: %s", self.path, e)
            return
        now = time.time()
        oldest = now - self.window_s - self.average_s
        for t, p in data:
            if oldest <= t <= now:
                self._samples.append((float(t), float(p)))
        log.info("loaded %d pressure history samples", len(self._samples))

    def save(self) -> None:
        tmp = self.path + ".tmp"
        try:
            with open(tmp, "w") as f:
                json.dump([[round(t, 1), round(p, 3)] for t, p in self._samples], f)
            os.replace(tmp, self.path)
        except OSError as e:
            log.warning("could not save pressure history: %s", e)
        self._last_save = time.time()

    def add(self, pressure_hpa: float, now: float | None = None) -> None:
        now = time.time() if now is None else now
        # Drop samples from the "future" (e.g. the clock was corrected by NTP after boot).
        while self._samples and self._samples[-1][0] > now:
            self._samples.pop()
        self._samples.append((now, pressure_hpa))
        oldest = now - self.window_s - self.average_s
        while self._samples and self._samples[0][0] < oldest:
            self._samples.popleft()
        if now - self._last_save >= self.save_every:
            self.save()

    def _mean(self, start: float, end: float) -> float | None:
        values = [p for t, p in self._samples if start <= t <= end]
        return sum(values) / len(values) if values else None

    def trend(self, now: float | None = None) -> float | None:
        """Pressure change in hPa over the window, or None if not enough history yet.

        Compares the average of the last `average_s` seconds with the average of the
        same-length slot exactly one window earlier.
        """
        now = time.time() if now is None else now
        then = now - self.window_s
        past = self._mean(then - self.average_s, then)
        current = self._mean(now - self.average_s, now)
        if past is None or current is None:
            return None
        return current - past
