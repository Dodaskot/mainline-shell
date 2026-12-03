# SPDX-License-Identifier: MIT
"""Send overview card geometry on the private GTK Wayland connection."""
import ctypes as C
import os
from pathlib import Path


class Slot(C.Structure):
    _fields_ = [("id", C.c_uint32), ("x", C.c_int32), ("y", C.c_int32),
                ("width", C.c_int32), ("height", C.c_int32)]


class OverviewPreview:
    @classmethod
    def open(cls):
        if os.environ.pop("MAINLINE_SHELL_OVERVIEW_SOCKET", None) != "9":
            return None
        os.environ.pop("WAYLAND_SOCKET", None)
        directory = Path(os.environ.get("MAINLINE_SHELL_LIBDIR", Path(__file__).parent))
        try:
            library = C.CDLL(str(directory / "mainline-overview-bridge.so"))
        except OSError:
            return None
        library.overview_bridge_new.restype = C.c_void_p
        bridge = library.overview_bridge_new()
        return cls(library, bridge) if bridge else None

    def __init__(self, library, bridge):
        self.library = library
        self.bridge = bridge
        self.current = None
        library.overview_bridge_ready.argtypes = [C.c_void_p]
        library.overview_bridge_ready.restype = C.c_bool
        library.overview_bridge_clear.argtypes = [C.c_void_p]
        library.overview_bridge_clear.restype = None
        library.overview_bridge_update.argtypes = [C.c_void_p, C.c_void_p, C.POINTER(Slot), C.c_size_t]
        library.overview_bridge_update.restype = C.c_bool
        library.overview_bridge_free.argtypes = [C.c_void_p]
        library.overview_bridge_free.restype = None

    def ready(self):
        return self.library.overview_bridge_ready(self.bridge)

    def update(self, window, slots):
        payload = tuple(slots[:12])
        if not window or self.current == (window, payload):
            return
        pointer = C.pythonapi.PyCapsule_GetPointer
        pointer.argtypes = [C.py_object, C.c_char_p]
        pointer.restype = C.c_void_p
        geometry = (Slot * len(payload))(*(Slot(*slot) for slot in payload))
        if self.library.overview_bridge_update(self.bridge, pointer(window.__gpointer__, None),
                                               geometry, len(payload)):
            self.current = window, payload

    def clear(self):
        self.library.overview_bridge_clear(self.bridge)
        self.current = None

    def close(self):
        self.library.overview_bridge_free(self.bridge)
        self.current = None
