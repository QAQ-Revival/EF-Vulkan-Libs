from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from tools.entry_parts import partition, preview


class EntryPartTests(unittest.TestCase):
    def test_layout_and_callbacks_reassemble_exactly_in_manifest_order(self):
        text = ("namespace=Example\r\n[Constants]\r\nglobal $page=1\r\n"
                "[NativeMenuWardrobe]\r\nactive=1\r\n" +
                "".join(f"button={i},0,0,1,1,none,NativeActionPage\r\nvisible_if=$page=={i}\r\n"
                        for i in range(1, 30)) +
                "[NativeActionPage]\r\ncycle=$page,30")
        data = text.encode("utf-8-sig")
        entry, parts = partition(data, 8)
        self.assertEqual(entry + b"".join(parts.values()), data)
        self.assertTrue(parts)
        self.assertTrue(all(len(block.splitlines()) <= 8 for block in [entry, *parts.values()]))
        self.assertFalse(any(block.startswith(b"visible_if") for block in parts.values()))

    def test_preview_does_not_overwrite_existing_scripts(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            source, output = root/"体型.efvk", root/"preview"
            original = "namespace=Test\n[Constants]\nglobal $x=0\n[Present]\n$x=1\n".encode()
            source.write_bytes(original)
            count = preview(source, output, 3)
            lines = (output/"ef-vulkan.mod.preview").read_text("utf-8").splitlines()
            self.assertEqual(lines[2], "entry = 体型.ini")
            self.assertEqual(count, len(lines)-3)
            restored = (output/source.name).read_bytes()
            for line in lines[3:]:
                restored += (output/line.partition(" = ")[2]).read_bytes()
            self.assertEqual(original, restored)
            self.assertEqual(original, source.read_bytes())
            with self.assertRaises(FileExistsError):
                preview(source, output)
