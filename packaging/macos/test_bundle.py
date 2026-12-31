"""Offline checks for the macOS bundler. No Apple tools or network required."""

import hashlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock
import zipfile

if __package__:
    from . import bundle
else:
    import bundle


def fixture(magic=bytes.fromhex("cffaedfe07000001")):
    data = io.BytesIO()
    with zipfile.ZipFile(data, "w") as archive:
        archive.writestr("xray", magic)
        for name in bundle.RESOURCES:
            archive.writestr(name, name.encode())
        archive.writestr("../unexpected", b"ignored")
    return data.getvalue()


class BundleTests(unittest.TestCase):
    def setUp(self):
        root = bundle.ROOT / ".tmp"
        root.mkdir(exist_ok=True)
        temp = tempfile.TemporaryDirectory(dir=root)
        self.addCleanup(temp.cleanup)
        self.app = Path(temp.name).resolve() / "Example App.app"

    def test_only_pinned_files_are_installed(self):
        payload = fixture()
        with mock.patch.dict(bundle.CORE, sha256=hashlib.sha256(payload).hexdigest()):
            bundle.install_core(self.app, payload)
        self.assertEqual({file.relative_to(self.app).as_posix() for file in self.app.rglob("*") if file.is_file()},
                         {"Contents/Helpers/xray", *("Contents/Resources/core/xray/" + name
                                                    for name in ("geoip.dat", "geosite.dat", "README.md", "LICENSE"))})
        self.assertFalse((self.app.parent / "unexpected").exists())

    def test_checksum_and_intel_slice_required_before_write(self):
        payload = fixture(b"invalid")
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            bundle.install_core(self.app, payload)
        with mock.patch.dict(bundle.CORE, sha256=hashlib.sha256(payload).hexdigest()):
            with self.assertRaisesRegex(ValueError, "Mach-O"):
                bundle.install_core(self.app, payload)
        self.assertFalse(self.app.exists())

    def test_external_and_missing_dependencies_are_rejected(self):
        binary = self.app / bundle.CLIENT
        library = self.app / "Contents/Frameworks/example.dylib"
        library.parent.mkdir(parents=True)
        library.touch()

        def check(name):
            commands = f"cmd LC_SEGMENT_64\n cmd LC_LOAD_DYLIB\n cmdsize 56\n name {name} (offset 24)"
            bundle.check_load_commands(self.app, binary, commands)

        for valid in ("/usr/lib/libSystem.B.dylib",
                      "@executable_path/../Frameworks/example.dylib", "@loader_path/../Frameworks/example.dylib"):
            check(valid)
        for invalid in ("/usr/local/opt/curl/lib/libcurl.dylib", "@rpath/example.dylib",
                        "@rpath/missing.dylib", "@loader_path/../../other"):
            with self.assertRaisesRegex(ValueError, "Unbundled dependency"):
                check(invalid)

    def test_qt_plugins_are_relinked_and_rechecked_before_signing(self):
        plugin = self.app / "Contents/PlugIns/platforms/libqcocoa.dylib"
        framework = "QtGui.framework/Versions/A/QtGui"
        target = self.app / "Contents/Frameworks" / framework
        target.parent.mkdir(parents=True)
        target.touch()
        original = "@rpath/" + framework
        fixed = "@executable_path/../Frameworks/" + framework
        commands = f"cmd LC_SEGMENT_64\n cmd LC_LOAD_DYLIB\n cmdsize 80\n name {original} (offset 24)"
        with mock.patch.object(bundle, "run", side_effect=["", commands.replace(original, fixed)]) as run:
            bundle.check_load_commands(self.app, plugin, commands, prepare=True)
        self.assertEqual(run.call_args_list, [
            mock.call("install_name_tool", "-change", original, fixed, plugin),
            mock.call("otool", "-arch", "x86_64", "-l", plugin),
        ])
        with mock.patch.object(bundle, "run", return_value=commands), self.assertRaisesRegex(ValueError, "Unbundled"):
            bundle.check_load_commands(self.app, plugin, commands, prepare=True)

    def test_signed_app_is_last(self):
        binaries = {self.app / bundle.CLIENT, self.app / bundle.XRAY}
        with mock.patch.object(bundle, "run") as run:
            bundle.sign(self.app, binaries)
        self.assertEqual([item.args[-1] for item in run.call_args_list], [self.app / bundle.XRAY, self.app])

    def test_smoke_test_runs_only_version_and_offline_config_checks(self):
        def probe(path, *args, env, timeout, cwd):
            self.assertLessEqual(timeout, 15)
            self.assertEqual(env["HOME"], cwd)
            self.assertEqual(env["XRAY_LOCATION_ASSET"], str(self.app / bundle.ASSETS))
            if path == self.app / bundle.CLIENT:
                self.assertEqual(args, ("--version",))
                self.assertEqual(env["QT_QPA_PLATFORM"], "cocoa")
                return "qxray 1.2.3\n"
            self.assertEqual(path, self.app / bundle.XRAY)
            if args == ("--version",):
                return f"Xray {bundle.CORE['version'][1:]} (test)"
            self.assertEqual(args[:3], ("run", "-test", "-c"))
            rules = json.loads(args[-1].read_text())["routing"]["rules"]
            self.assertEqual(rules[0]["ip"], ["geoip:private"])
            self.assertEqual(rules[1]["domain"], ["geosite:cn"])

        with mock.patch.object(bundle, "run", side_effect=probe) as run:
            bundle.smoke_test(self.app, "1.2.3")
        self.assertEqual(run.call_count, 3)


if __name__ == "__main__":
    unittest.main()
