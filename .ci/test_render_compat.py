import ctypes
import json
import struct
import unittest
from pathlib import Path


class RenderCompatTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        path = Path(__file__).resolve().parents[1] / "build_linux64/libavs.so"
        if not path.exists():
            raise unittest.SkipTest("build libavs with .ci/tasks.sh build-linux64")
        cls.lib = ctypes.CDLL(str(path))
        signatures = {
            "avs_init": (
                [ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.c_void_p],
                ctypes.c_void_p,
            ),
            "avs_free": ([ctypes.c_void_p], None),
            "avs_preset_set": ([ctypes.c_void_p, ctypes.c_char_p], ctypes.c_bool),
            "avs_preset_set_legacy": (
                [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t],
                ctypes.c_bool,
            ),
            "avs_preset_get": (
                [ctypes.c_void_p, ctypes.c_bool, ctypes.c_bool],
                ctypes.c_char_p,
            ),
            "avs_preset_get_legacy": (
                [ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t)],
                ctypes.c_void_p,
            ),
            "avs_render_frame": (
                [
                    ctypes.c_void_p,
                    ctypes.c_void_p,
                    ctypes.c_size_t,
                    ctypes.c_size_t,
                    ctypes.c_int64,
                    ctypes.c_bool,
                    ctypes.c_int,
                ],
                ctypes.c_bool,
            ),
        }
        for name, (args, result) in signatures.items():
            function = getattr(cls.lib, name)
            function.argtypes = args
            function.restype = result

    def setUp(self):
        self.avs = self.lib.avs_init(b".", 1, 1, None)
        self.assertTrue(self.avs)
        self.addCleanup(self.lib.avs_free, self.avs)

    def load(self, components):
        preset = {
            "preset format version": "0",
            "config": {"Clear": True},
            "components": components,
        }
        self.assertTrue(self.lib.avs_preset_set(self.avs, json.dumps(preset).encode()))

    def render(self, frame=0, beat=False):
        pixels = (ctypes.c_uint32 * 64)()
        self.assertTrue(
            self.lib.avs_render_frame(self.avs, pixels, 8, 8, frame * 33, beat, 0)
        )
        return [pixel & 0xFFFFFF for pixel in pixels]

    @staticmethod
    def effect(name, **config):
        return {"effect": name, "config": config}

    def clear(self, color):
        return self.effect("Clear Screen", Color=color, **{"Blend Mode": "Replace"})

    def test_legacy_buffer_indices_and_roundtrip(self):
        magic = b"Nullsoft AVS Preset 0.2\x1a"
        for index in (0, 1, 7):
            with self.subTest(index=index):
                save = struct.pack("<4i", 0, index, 0, 128)
                effect_list = bytes((0x80, 0, 12, 12, 36)) + struct.pack(
                    "<8i", 128, 128, index, index, 0, 0, 0, 1
                )
                preset = (
                    magic
                    + b"\x01"
                    + struct.pack("<ii", 18, len(save))
                    + save
                    + struct.pack("<ii", -2, len(effect_list))
                    + effect_list
                )
                self.assertTrue(
                    self.lib.avs_preset_set_legacy(self.avs, preset, len(preset))
                )
                components = json.loads(
                    self.lib.avs_preset_get(self.avs, False, False)
                )["components"]
                self.assertEqual(components[0]["config"]["Buffer"], index + 1)
                self.assertEqual(
                    components[1]["config"]["Input Blend Buffer"], index + 1
                )
                self.assertEqual(
                    components[1]["config"]["Output Blend Buffer"], index + 1
                )
                length = ctypes.c_size_t()
                data = self.lib.avs_preset_get_legacy(self.avs, ctypes.byref(length))
                self.assertTrue(data)
                saved = ctypes.string_at(data, length.value)
                self.assertIn(struct.pack("<ii", 18, len(save)) + save, saved)
                self.assertIn(effect_list, saved)

    def test_beat_flags_do_not_swap_framebuffers(self):
        for beat in (False, True):
            with self.subTest(beat=beat):
                self.load(
                    [
                        self.clear("rgb0_8(40, 80, 120)"),
                        self.effect("Custom BPM", Mode="Skip Beats", Skip=2),
                    ]
                )
                for frame in range(4):
                    self.assertEqual(self.render(frame, beat), [0x285078] * 64)

    def test_beat_override_reaches_following_effects(self):
        for beat in (False, True):
            with self.subTest(beat=beat):
                self.load(
                    [
                        self.clear("rgb0_8(0, 0, 0)"),
                        self.effect("Custom BPM", Mode="Invert"),
                        self.effect(
                            "On Beat Clear",
                            Color="rgb0_8(255, 255, 255)",
                            **{"Blend Mode": "Replace", "Every N Beats": 1},
                        ),
                    ]
                )
                self.assertEqual(self.render(beat=beat), [0 if beat else 0xFFFFFF] * 64)

    def test_effect_list_blend_weights(self):
        for direction in ("Input", "Output"):
            for mode in ("Adjustable", "Buffer"):
                for weight in (0, 64, 192, 255):
                    with self.subTest(direction=direction, mode=mode, weight=weight):
                        components = []
                        if mode == "Buffer":
                            components = [
                                self.clear(f"rgb0_8({weight}, {weight}, {weight})"),
                                self.effect("Buffer Save", Action="Save", Buffer=1),
                            ]
                        components.append(self.clear("rgb0_8(128, 128, 128)"))
                        config = {
                            "Input Blend Mode": "Ignore",
                            "Output Blend Mode": "Replace",
                            f"{direction} Blend Mode": mode,
                            f"{direction} Blend Adjustable": weight,
                        }
                        children = (
                            []
                            if direction == "Input"
                            else [self.clear("rgb0_8(0, 0, 0)")]
                        )
                        components.append(
                            {
                                "effect": "Effect List",
                                "config": config,
                                "components": children,
                            }
                        )
                        self.load(components)
                        factor = weight if direction == "Input" else 255 - weight
                        level = (
                            128
                            if mode == "Adjustable" and factor == 255
                            else (128 * factor) >> 8
                        )
                        self.assertEqual(self.render(), [level * 0x010101] * 64)


if __name__ == "__main__":
    unittest.main()
