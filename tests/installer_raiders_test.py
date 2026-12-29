"""installer/raiders.py path_overlap: each pair of overlapping folders gets its own message (SPR issue #27).

    python tests/installer_raiders_test.py
"""
import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import raiders as R  # noqa: E402


class PathOverlap(unittest.TestCase):
    base = Path('/games').resolve()

    def check(self, dest, temp, inputs, expected):
        error = R.path_overlap(self.base / dest, self.base / temp, [self.base / p for p in inputs])
        self.assertEqual(error.id if error else None, expected)

    def test_separate_folders_pass(self):
        self.check('SPR', '.spr-setup/spr-SPR-1', ['raiders.nup'], None)
        self.check('SPR', 'setup/temp/spr-SPR-1', ['dump/exefs', 'dump/romfs'], None)

    def test_install_folder_around_the_setup(self):
        # The Windows release's work folder is <release>/temp: an install folder that is the release folder holds it.
        self.check('setup', 'setup/temp/spr-setup-1', ['raiders.nup'], 'spr.dest_holds_setup')
        self.check('', 'setup/temp/spr-x-1', [], 'spr.dest_holds_setup')

    def test_install_folder_around_the_dump(self):
        self.check('', '.spr-setup/x', ['raiders.nup'], 'spr.dest_holds_setup')
        self.check('SPR', 'tmp/x', ['SPR/raiders.nup'], 'spr.dest_holds_source')
        self.check('dump/SPR', 'tmp/x', ['dump'], 'spr.dest_holds_source')

    def test_dump_in_the_work_folder(self):
        self.check('SPR', 'setup/temp/x', ['setup/temp/x/raiders.nup'], 'spr.setup_holds_source')

    def test_catalog_has_the_messages(self):
        catalog = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        for key in ('spr.dest_holds_setup', 'spr.dest_holds_source', 'spr.setup_holds_source'):
            self.assertIn('{path}', catalog[key])
            self.assertIn('{other}', catalog[key])


class NewDestination(unittest.TestCase):
    """A first setup takes an empty install folder, one an interrupted first run left, or one where a launcher already
    put the game's mods/ (Infinity Launcher installs RaidersMP into <install>/game/mods before the setup runs)."""

    def refused(self, dest):
        with self.assertRaises(R.InstallError) as e:
            R.check_new_destination(dest)
        self.assertEqual(e.exception.id, 'spr.dest_unrelated')

    def test_mods_folder_alone_counts_as_empty(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / 'game'
            dest.mkdir()
            R.check_new_destination(dest)   # empty
            (dest / 'mods' / 'raidersmp').mkdir(parents=True)
            (dest / 'mods' / 'raidersmp' / 'mod.json').write_text('{}', encoding='utf-8')
            R.check_new_destination(dest)
            (dest / R.DEST_OWNER).write_text(json.dumps({'game': R.GAME, 'destination': str(dest)}), encoding='utf-8')
            R.check_new_destination(dest)   # a first run that stopped, with the mods

    def test_other_files_are_refused(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / 'game'
            (dest / 'mods').mkdir(parents=True)
            (dest / 'saves').mkdir()
            self.refused(dest)
            (dest / 'saves').rmdir()
            (dest / 'mods').rmdir()
            (dest / 'mods').write_text('', encoding='utf-8')   # a file named mods is not the mods folder
            self.refused(dest)


class Meters(unittest.TestCase):
    """The long steps' progress, read from the lines their tools write (lines as a first install of update 65536 wrote
    them), fed in pieces as wait_metered reads them."""

    def feed(self, meter, *pieces):
        return [meter(p) for p in pieces]

    def test_romfs_files(self):
        got = self.feed(R.romfs_meter(), 'exefs: package [1] update 1.1.0 to X\n  exefs: 5/5 files, 0.05 of 0.05 GB\n',
                        '  romfs: 200/46439 files, 0.00 of 13.84 GB (4 MB/s)\n  romfs: 400/46439 files, 0.10 of 13.84 GB\n',
                        '')
        self.assertEqual(got, [None, (400, 46439, 'objects'), (400, 46439, 'objects')])

    def test_compile_counts_objects_not_the_link(self):
        got = self.feed(R.compile_meter(), 'build_game: 522 generated files in 3 modules\n',
                        '[1/669] CC temp/gen/main/main_0002.c\n[2/669] CC temp/gen/main/main_0005.c\n',
                        '[669/669] CC temp/gen/sdk/sdk_0055.c\nobjects verified: 669\n[1/1] LINK temp/build/spr-recomp.exe\n')
        self.assertEqual(got, [None, (2, 669, 'objects'), (669, 669, 'objects')])

    def test_lift_counts_chunks_written(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            gen = Path(tmp)
            meter = R.lift_meter(gen)
            self.assertIsNone(meter('Raiders fixed tick: procFrame at 0x31b8c60\n'))
            (gen / 'main').mkdir()
            for i in range(3):
                (gen / 'main' / f'main_{i:04}.c').write_text('', encoding='utf-8')
            (gen / 'main' / 'manifest.json').write_text('{}', encoding='utf-8')
            got = meter('main: 212406 functions (210289 seeds, 5 rounds), 460 chunks, discovery 2.5s\n'
                        'sdk: 45972 functions (35941 seeds, 2 rounds), 56 chunks, discovery 0.2s\n')
            self.assertEqual(got, (3, 516, 'chunks'))

    def test_shares_of_a_step(self):
        meter = R.share_meter(R.counted(r'seed (\d+) of (\d+) stages', 'shaders'), *R.SHADER_SPANS['translate'])
        lo, hi = R.SHADER_SPANS['translate']
        self.assertIsNone(meter('[host] vk: using gpu 1\n'))
        self.assertEqual(meter('[host] gfx_shader: prepare: NVN 2 seed 1845 of 3690 stages, 1845 translated\n'),
                         ((lo + hi) // 2, 100, 'percent'))
        warm = R.share_meter(R.counted(r'(\d+) of (\d+) variants', 'shaders'), *R.SHADER_SPANS['warm'])
        self.assertEqual(warm('prebuild preparation done: 4958 of 4958 variants in 233374 ms\n'), (100, 100, 'percent'))


class Events(unittest.TestCase):
    """What a launcher reads of the setup's stdout: errors with their English text, and plain progress lines."""

    def reporter(self, plain):
        import io
        import os
        from unittest import mock
        from installer.events import Reporter
        out = io.StringIO()
        with mock.patch.dict(os.environ, {'SPR_PLAIN_PROGRESS': '1' if plain else '0'}):
            rep = Reporter(out=out)
        rep.weights = {'check': 1, 'compile': 3}
        return rep, out

    def test_error_says_its_text(self):
        rep, out = self.reporter(False)
        rep.error('spr.dest_unrelated', {'path': 'C:/Games/game'})
        event = json.loads(out.getvalue())
        self.assertEqual(event['message'],
                         'Choose an empty destination or a folder already owned by SPR Recomp setup: C:/Games/game.')

    def test_plain_lines_follow_the_steps(self):
        rep, out = self.reporter(True)
        rep.emit('plan', run=['check', 'compile'], skip={})
        rep.step('check', 'started')
        rep.step('check', 'done', seconds=1)
        rep.step('compile', 'started')
        rep.progress('compile', 'dkb_run', 300, 669, 'objects', force=True)
        rep.progress('compile', 'dkb_run', 100, 669, 'objects', force=True)   # a second tool: the bar stays
        rep.step('compile', 'done', seconds=9)
        lines = out.getvalue().splitlines()
        plain = [line.split(' ', 2)[:2] for line in lines if line.startswith('progress ')]
        self.assertEqual([float(f) for _, f in plain], [0.0, 0.25, 0.25, 0.586, 0.586, 1.0])
        self.assertTrue(all(json.loads(line) for line in lines if not line.startswith('progress ')))

    def test_no_plain_lines_by_default(self):
        rep, out = self.reporter(False)
        rep.emit('plan', run=['check'], skip={})
        rep.step('check', 'started')
        self.assertFalse([line for line in out.getvalue().splitlines() if not line.startswith('{')])


class OwnRomfs(unittest.TestCase):
    """A RomFS folder lands in the install folder, which then runs without the dump (SPR issue #32)."""

    def test_tree_linked_or_copied(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            src, dst = Path(tmp) / 'dump' / 'romfs', Path(tmp) / 'SPR' / '.setup-nup' / 'romfs'
            (src / 'Shader').mkdir(parents=True)
            (src / 'Shader' / 'a.bin').write_bytes(b'shader')
            (src / 'Pack.zs').write_bytes(b'pack')
            R.link_or_copy_tree(src, dst)
            self.assertEqual(R.romfs_listing(dst), R.romfs_listing(src))
            self.assertTrue(R.romfs_ok(dst))
            self.assertTrue(R.same_device(src, Path(tmp) / 'SPR' / 'not-yet'))
            for p in src.rglob('*'):   # the install keeps its RomFS when the dump goes
                if p.is_file():
                    p.unlink()
            self.assertEqual((dst / 'Shader' / 'a.bin').read_bytes(), b'shader')

    def test_romfs_in_use_stays_whole(self):
        import os
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            romfs, part = Path(tmp) / 'SPR' / 'romfs', Path(tmp) / 'SPR' / R.NUP_PART
            for root, content in ((romfs, b'old'), (part / 'romfs', b'new')):
                (root / 'Pack').mkdir(parents=True)
                for name in 'abc':
                    (root / 'Pack' / name).write_bytes(content)
            if os.name == 'nt':   # elsewhere a folder with open files moves
                with (romfs / 'Pack' / 'b').open('rb'), self.assertRaises(R.InstallError) as refused:   # the game runs
                    R.replace_romfs(romfs, part)
                self.assertEqual(refused.exception.id, 'compile.exe_in_use')
                self.assertEqual([p.read_bytes() for p in sorted((romfs / 'Pack').iterdir())], [b'old'] * 3)
            R.replace_romfs(romfs, part)
            self.assertEqual([p.read_bytes() for p in sorted((romfs / 'Pack').iterdir())], [b'new'] * 3)

    def test_update_uses_own_romfs_when_dump_is_gone(self):
        import tempfile
        from types import SimpleNamespace
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / 'SPR'
            (dest / 'exefs').mkdir(parents=True)
            (dest / 'exefs' / 'main').write_bytes(b'')
            (dest / 'romfs' / 'Shader').mkdir(parents=True)
            dump = Path(tmp) / 'dump'
            old = {'sources': {'exefs': str(dump / 'exefs'), 'romfs': str(dump / 'romfs')}}
            none = SimpleNamespace(exefs=None, romfs=None, nup=None)
            self.assertTrue(R.own_data(dest, old, none))
            (dump / 'exefs').mkdir(parents=True)
            (dump / 'romfs').mkdir(parents=True)
            self.assertFalse(R.own_data(dest, old, none))   # the dump is still there: rebuild from it


class KeptRomfs(unittest.TestCase):
    """A run that keeps the RomFS of the install folder needs no space for it, and it notices a lost file."""

    def test_space_counts_the_romfs_only_when_it_is_written(self):
        import tempfile
        from collections import namedtuple
        from types import SimpleNamespace
        from unittest.mock import Mock, patch
        usage = namedtuple('usage', 'total used free')
        with tempfile.TemporaryDirectory() as tmp:
            for writes in (True, False):
                with self.subTest(writes=writes):
                    ctx = SimpleNamespace(dest=Path(tmp) / 'SPR', temp=Path(tmp) / 'work', reporter=Mock(),
                                          info={'romfs_size': 20 << 30}, will_run=lambda step: writes,
                                          verify_kept=Mock())
                    free = R.DEST_NEED + R.TEMP_NEED + (1 << 30)
                    with patch.object(R.shutil, 'disk_usage', return_value=usage(0, 0, free)), \
                            patch.object(R.Check, 'host'):
                        if writes:
                            with self.assertRaises(R.InstallError) as caught:
                                R.Check().run(ctx)
                            self.assertEqual(caught.exception.id, 'dkb.space')
                        else:
                            R.Check().run(ctx)

    def test_lost_or_cut_file_is_extracted_again(self):
        import tempfile
        from types import SimpleNamespace
        with tempfile.TemporaryDirectory() as tmp:
            romfs = Path(tmp) / 'romfs'
            (romfs / 'Shader').mkdir(parents=True)
            (romfs / 'Shader' / 'a.bin').write_bytes(b'shader')
            (romfs / 'Pack.zs').write_bytes(b'pack')
            listing = R.romfs_listing(romfs)
            ctx = SimpleNamespace(dest=Path(tmp), info={'hashes': {}, 'romfs_dir': str(romfs), 'romfs_files': 2,
                                                        'romfs_listing': listing})
            current = lambda: R.Data().current(ctx, {'romfs_files': 2})
            self.assertTrue(current())
            (romfs / 'extra.txt').write_bytes(b'')   # a file the player added is no reason to replace the folder
            self.assertTrue(current())
            (romfs / 'Pack.zs').write_bytes(b'pa')
            self.assertFalse(current())
            (romfs / 'Pack.zs').unlink()
            self.assertFalse(current())


class DirectMouseLift(unittest.TestCase):
    def test_setup_requests_detection_and_warns_when_unavailable(self):
        import tempfile
        from types import SimpleNamespace
        from unittest.mock import Mock, patch

        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / 'SPR'
            ctx = SimpleNamespace(dest=dest, temp=Path(tmp) / 'work', reporter=Mock(),
                                  layout=SimpleNamespace(python=sys.executable, recomp=ROOT / 'recomp'),
                                  options=SimpleNamespace(jobs=2))
            header = ctx.temp / 'gen' / 'patches.h'
            for available in (True, False):
                with self.subTest(available=available):
                    ctx.reporter.reset_mock()
                    response = '#define RT_RAIDERS_PITCH_MAP 0x7002466510ull\n' if available else ''
                    with patch.object(R, 'plain_outputs'), patch.object(
                            R, 'run_tool', side_effect=lambda *args, **kw: header.write_text(response)) as run_tool:
                        R.Lift().run(ctx)
                    self.assertIn('--raiders-mouse', run_tool.call_args.args[2])
                    if available:
                        ctx.reporter.warning.assert_not_called()
                    else:
                        ctx.reporter.warning.assert_called_once_with('warn.spr_direct_mouse_unavailable')


if __name__ == '__main__':
    unittest.main()
