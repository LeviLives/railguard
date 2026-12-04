"""Host-side tools for RailGuard: talk to the simulator or a real board the same way."""

from .device import Device, DeviceError, Fault, RailConfig, open_serial, open_sim

__all__ = ["Device", "DeviceError", "Fault", "RailConfig", "open_serial", "open_sim"]
