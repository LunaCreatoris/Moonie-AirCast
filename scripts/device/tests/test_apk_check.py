"""apk-check on synthetic APKs: every ABI of config/abis.txt, no other, ELF kind, 16 KB alignment, and the
libraries each native library needs (Android system libraries only, never libc++_shared.so)."""

import struct
import unittest
import zipfile

from helpers import Sandbox, good_libs, make_apk, make_elf


class ApkCheck(Sandbox):
    def apk(self, libs, name="app.apk", **kwargs):
        out = self.build / "out"
        out.mkdir(parents=True, exist_ok=True)
        return make_apk(out / name, libs, **kwargs)

    def check(self, *args):
        return self.run_tool("apk-check", *args)

    def test_good_apk_passes(self):
        self.apk(good_libs())
        result = self.check()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("OK   app.apk: arm64-v8a, armeabi-v7a, x86_64", result.stdout)

    def test_good_apk_with_16k_stored_libs_passes(self):
        self.apk(good_libs(), stored_align=16384)
        result = self.check()
        self.assertEqual(result.returncode, 0, result.stdout)

    def test_missing_abi(self):
        self.apk(good_libs(("arm64-v8a", "x86_64")))
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("missing lib/armeabi-v7a/libaircast.so", result.stdout)

    def test_missing_main_library_next_to_others(self):
        libs = good_libs()
        libs["lib/x86_64/libother.so"] = libs.pop("lib/x86_64/libaircast.so")
        self.apk(libs)
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("missing lib/x86_64/libaircast.so", result.stdout)

    def test_extra_abi(self):
        libs = good_libs()
        libs["lib/x86/libaircast.so"] = make_elf("x86", 4096)
        self.apk(libs)
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("extra ABI lib/x86/", result.stdout)

    def test_misaligned_arm64_elf(self):
        libs = good_libs()
        libs["lib/arm64-v8a/libaircast.so"] = make_elf("arm64-v8a", 4096)
        self.apk(libs)
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("lib/arm64-v8a/libaircast.so: LOAD segment alignment [4096], needs 16384", result.stdout)

    def test_misaligned_bundled_arm64_library_counts_too(self):
        libs = good_libs()
        libs["lib/arm64-v8a/libc++_shared.so"] = make_elf("arm64-v8a", 4096)
        self.apk(libs)
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("libc++_shared.so: LOAD segment alignment", result.stdout)

    def test_system_libraries_only_passes(self):
        libs = good_libs()
        system = ["libc.so", "libm.so", "libdl.so", "liblog.so", "libandroid.so", "libmediandk.so", "libaaudio.so",
                  "libEGL.so", "libGLESv2.so"]
        for abi in ("arm64-v8a", "armeabi-v7a", "x86_64"):
            libs[f"lib/{abi}/libaircast.so"] = make_elf(abi, 16384 if abi == "arm64-v8a" else 4096, needed=system)
        self.apk(libs)
        result = self.check()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_shared_cpp_runtime_needed_fails(self):
        libs = good_libs()
        libs["lib/armeabi-v7a/libaircast.so"] = make_elf("armeabi-v7a", 4096, needed=["libc.so", "libc++_shared.so"])
        self.apk(libs)
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("lib/armeabi-v7a/libaircast.so: needs libc++_shared.so", result.stdout)

    def test_unknown_needed_library_fails_on_64_bit(self):
        libs = good_libs()
        libs["lib/x86_64/libaircast.so"] = make_elf("x86_64", 4096, needed=["libc.so", "libfoo.so"])
        self.apk(libs)
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("lib/x86_64/libaircast.so: needs libfoo.so", result.stdout)

    def test_truncated_dynamic_section_is_reported(self):
        libs = good_libs()
        libs["lib/x86_64/libaircast.so"] = make_elf("x86_64", 4096, needed=["libc.so"])[:-120]
        self.apk(libs)
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("lib/x86_64/libaircast.so:", result.stdout)

    def test_non_power_of_two_alignment(self):
        libs = good_libs()
        libs["lib/arm64-v8a/libaircast.so"] = make_elf("arm64-v8a", 20000)
        self.apk(libs)
        self.assertEqual(self.check().returncode, 1)

    def test_4k_is_enough_for_32_bit(self):
        self.apk(good_libs())
        self.assertEqual(self.check().returncode, 0)

    def test_misaligned_stored_library_in_the_zip(self):
        self.apk(good_libs(), stored_align=-16384)
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("lib/arm64-v8a/libaircast.so: stored at offset", result.stdout)

    def test_wrong_machine(self):
        libs = good_libs()
        libs["lib/arm64-v8a/libaircast.so"] = make_elf("x86_64", 16384)
        self.apk(libs)
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("machine 62, expected class 2 machine 183", result.stdout)

    def test_not_an_elf(self):
        libs = good_libs()
        libs["lib/armeabi-v7a/libaircast.so"] = b"not an elf at all" * 8
        self.apk(libs)
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("lib/armeabi-v7a/libaircast.so: not an ELF file", result.stdout)

    def test_truncated_program_headers(self):
        libs = good_libs()
        libs["lib/x86_64/libaircast.so"] = make_elf("x86_64", 4096)[:80]
        self.apk(libs)
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("truncated program headers", result.stdout)

    def test_not_a_zip(self):
        out = self.build / "out"
        out.mkdir(parents=True)
        (out / "broken.apk").write_bytes(b"nope")
        result = self.check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("not a readable APK", result.stdout)

    def test_no_apk(self):
        result = self.check()
        self.assertEqual(result.returncode, 2)
        self.assertIn("no APK", result.stderr)

    def test_explicit_paths_and_every_apk_checked(self):
        good = make_apk(self.root / "good.apk", good_libs())
        bad = make_apk(self.root / "bad.apk", good_libs(("arm64-v8a",)))
        result = self.check(str(good), str(bad))
        self.assertEqual(result.returncode, 1)
        self.assertIn("OK   good.apk", result.stdout)
        self.assertIn("FAIL bad.apk", result.stdout)

    def test_abi_list_comes_from_the_config_file(self):
        abis = self.root / "abis.txt"
        abis.write_text("# only one\narm64-v8a\n", encoding="utf-8")
        self.apk(good_libs(("arm64-v8a",)))
        result = self.run_tool("apk-check", env={"AIRCAST_ABIS_FILE": str(abis)})
        self.assertEqual(result.returncode, 0, result.stdout)

    def test_unknown_abi_in_config(self):
        abis = self.root / "abis.txt"
        abis.write_text("riscv64\n", encoding="utf-8")
        self.apk({})
        result = self.run_tool("apk-check", env={"AIRCAST_ABIS_FILE": str(abis)})
        self.assertEqual(result.returncode, 1)
        self.assertIn("unknown ABI riscv64", result.stdout)

    def test_fixture_really_is_stored_when_asked(self):
        path = self.apk(good_libs(), stored_align=16384)
        with zipfile.ZipFile(path) as archive:
            self.assertEqual(archive.getinfo("lib/arm64-v8a/libaircast.so").compress_type, zipfile.ZIP_STORED)


    def test_corrupted_library_is_reported_not_a_crash(self):
        # A bit flipped in a stored library (a bad copy, a broken download): its CRC no longer matches.
        # Expected: "FAIL bad.apk" with exit 1, no traceback, and the next APK is still checked.
        bad = self.apk(good_libs(), name="bad.apk", stored_align=16384)
        self.apk(good_libs(), name="good.apk")
        data = bytearray(bad.read_bytes())
        with zipfile.ZipFile(bad) as archive:
            info = archive.getinfo("lib/arm64-v8a/libaircast.so")
        start = data.index(b"\x7fELF", info.header_offset)
        data[start + 100] ^= 0xFF
        bad.write_bytes(bytes(data))
        result = self.run_tool("apk-check")
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn("FAIL bad.apk", result.stdout)
        self.assertIn("OK   good.apk", result.stdout)

    def test_relocatable_object_is_not_a_shared_library(self):
        # e_type 1 (ET_REL, an object file renamed .so) cannot be loaded by Android. Expected: apk-check fails it.
        libs = good_libs()
        elf = bytearray(make_elf("arm64-v8a"))
        struct.pack_into("<H", elf, 16, 1)
        libs["lib/arm64-v8a/libaircast.so"] = bytes(elf)
        self.apk(libs)
        result = self.run_tool("apk-check")
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertIn("lib/arm64-v8a/libaircast.so", result.stdout)


if __name__ == "__main__":
    unittest.main()
