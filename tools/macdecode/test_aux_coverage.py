"""Small trace fixtures without an Apple image or ROM."""
import unittest

import aux_coverage as coverage


class Coverage(unittest.TestCase):
    def test_reference(self):
        log = """aline 47e03bf0 abf9 D0=0000040c
  before ticks=00000000
  flags=7a00 stack=00000000002f0000
  nested 40819e18 a874 stack=00
  nested 002ceeee a898 stack=00
  nested 00e18ada a898 stack=00
aline 47e09d82 a88f D0=00000000
  flags=7a00 stack=001300000000
aline 47e09264 a260 D0=00000007
47f03b18 trap0 #54 00000003 20005100 00000000
47f03b18 trap0 #54 00000003 40125401 00000000
000503dc trap0 #5 00001000 00000000 00000000
aline 47e0c500 a9f4 D0=00000000
47f05e84 trap0 #59 3fffeeec 3ffff708 3ffffe44 b'/bin/sh'
00009cb2 trap0 #1 00000000 00403d16 fffffe20
"""
        self.assertEqual([k for k, _ in coverage.reference(log)],
                         ['ABF9/47', 'A898', 'A88F/19', 'A260/7', 'UI/0', 'IO/40125401',
                          'A9F4', 'SYS/59', 'SYS/1'])
        for bad in (log.replace('a9f4', 'a912'), log.replace('#1 00000000', '#1 00000001')):
            with self.assertRaises(ValueError):
                list(coverage.reference(bad))

    def test_replay(self):
        log = """1 47f066e4 trap15 #127 00000000 00000000 00000000
  bridge a260 7 returned
  bridge afff 0 returned
  bridge a97d 0 stopped
1 47f066e4 trap15 #127 00000000 00000000 00000000
  bridge a08b 0 stopped
"""
        self.assertEqual(list(coverage.replay(log)), [
            ('SYS/127', 1, False), ('A260/7', 1, False), ('A97D', 1, True),
            ('SYS/127', 2, False), ('A08B', 2, True)])
        with self.assertRaises(ValueError):
            list(coverage.replay(log + '[Executor] fatal: test'))

    def test_shell_startup(self):
        text = """CommandShell URP=044bde00
aline 1002825a a08b D0=100271e0
  CTB block=0401
aline 47e085ce a9bf D0=ffffffff
aline 100278ea a08b D0=10026ad8
  CTB block=0302
"""
        rows = [dict(code='A08B', ref=0), dict(code='A9BF', ref=0)]
        ctb = coverage.shell_startup(text, [('', '  bridge a08b 1025 returned')], rows)
        self.assertEqual([(s['name'], s['returned']) for s in ctb],
                         [('InitCTBUtilities', True), ('TMNew', False)])
        self.assertFalse(ctb[1]['tested'])
        with self.assertRaises(ValueError):
            coverage.shell_startup(text, [], [dict(code='A08B'), dict(code='A9BF')], 'incomplete')
        probe = '''  bridge a08b 770 returned
  bridge a08b 778 returned
[desktop] request aux-poll: {"status":0,"output":"","error":""}
[desktop] request drawn: ["COFF terminal","Ready"]'''
        result = coverage.shell_startup(text, [], [dict(code='A08B'), dict(code='A9BF')], probe)
        self.assertTrue(result[1]['tested'])
        self.assertFalse(result[1]['returned'])
        self.assertEqual(rows[0]['startupHits'], 2)
        self.assertEqual(rows[0]['ref'], 0)
        self.assertEqual(rows[1]['startupFirst'], 2)
        with self.assertRaises(ValueError):
            coverage.shell_startup(text.replace('CTB block=0302', ''), [], rows)

    def test_shell_first(self):
        log = """1 47f066e4 trap15 #127 00000000 00000000 00000000
  path /mac/bin/%CommandShell
  bridge a08b 0 stopped
1 47f066e4 trap15 #127 00000000 00000000 00000000
  path /mac/bin/%cmdo
  bridge a9f4 0 returned
"""
        rows = list(coverage.replay(log))
        self.assertEqual([(code, job % 2) for code, job, _ in rows if code.startswith('A')],
                         [('A08B', 0), ('A9F4', 1)])

    def test_programs_follow_exec(self):
        log = """1 47f066e4 trap15 #127 00000000 00000000 00000000
  bridge a915 0 returned
1 47f05e84 trap0 #59 12345678 12345678 00000000
  path /bin/sh
1 00009c20 trap0 #54 00000002 40125401 00000000
2 00008cd0 trap0 #59 00000000 00000000 00000000
  path /bin/grep
2 47f03b18 trap0 #54 00000001 40125401 00000000
1 00009108 trap0 #7 00000000 00000000 00000000
2 00008cd0 trap0 #59 00000000 00000000 00000000
  path /private/name
2 00008cd0 trap0 #88 00000000 00000000 00000000
"""
        apps = {}
        root = list(coverage.replay(log, apps))
        self.assertEqual(apps['A915'], {'cmdo': 1})
        self.assertEqual(apps['IO/40125401'], {'sh': 1, 'grep': 1})
        self.assertEqual(apps['SYS/7'], {'sh': 1})
        self.assertNotIn('SYS/88', apps)
        self.assertEqual(sum(code == 'IO/40125401' for code, _, _ in root), 1)

    def test_nested_compiler_processes(self):
        log = """1 47f066e4 trap15 #127 00000000 00000000 00000000
  path /mac/bin/%CommandShell
  bridge a915 0 returned
1 forked 2
2 exec /bin/sh
2 forked 3
3 exec /bin/make
3 forked 4
4 00001234 trap0 #59 00000000 00000000 00000000
  path /bin/cc
4 00001234 trap0 #59 00000000 00000000 00000000
4 exec /bin/cc
4 forked 5
5 00001234 trap0 #6 00000000 00000000 00000000
5 exec /lib/ccom
5 00001234 trap0 #3 00000000 00000000 00000000
5 exec /tmp/private
5 00001234 trap0 #4 00000000 00000000 00000000
"""
        apps = {}
        list(coverage.replay(log, apps))
        self.assertEqual(apps['SYS/59'], {'make': 2})
        self.assertEqual(apps['SYS/6'], {'cc': 1})
        self.assertEqual(apps['SYS/3'], {'ccom': 1})
        self.assertNotIn('SYS/4', apps)

    def test_command_shell_child_before_exec(self):
        log = """1 47f066e4 trap15 #127 00000000 00000000 00000000
  path /mac/bin/%CommandShell
  bridge a08b 770 returned
1 47f05e90 trap0 #2 00000006 00000000 00000000
2 47f06a08 trap15 #146 ffffffff 00000000 00000000
2 47f05e84 trap0 #59 00000000 00000000 00000000
  path /bin/sh
2 00009c20 trap0 #54 00000000 40125401 00000000
"""
        apps = {}
        list(coverage.replay(log, apps))
        self.assertEqual(apps['SYS/146'], {'CommandShell': 1})
        self.assertEqual(apps['IO/40125401'], {'sh': 1})

    def test_redirection_label(self):
        self.assertEqual(coverage.workload("b'ls >/h4ot 2>/h4err'"), 'ls with redirection')
        self.assertEqual(coverage.workload("b'ls >/private'"), 'ls')

    def test_routes(self):
        routes = coverage.routes()
        for k in ('ABF9/47', 'ABF9/46', 'ABF9/25', 'ABF9/28', 'A88F/17', 'A88F/19', 'A260/1', 'A260/7',
                  'SYS/3', 'SYS/82', 'UI/40', 'IO/40125401', 'IO/80087467', 'UI/37', 'A86F', 'A9D2', 'A9E1', 'A9EA'):
            self.assertIn(k, routes)
        self.assertTrue(routes['A97D'].startswith('pascal.inc:'))
        self.assertTrue(routes['A23C'].startswith('bridge.cpp:'))
        for op in ('A92D', 'A938', 'A93E', 'A9BF', 'A94D', 'A951', 'A952', 'A933', 'A84F', 'A900', 'A902', 'A88D',
                   'A915', 'A916', 'A924', 'A922', 'A923', 'A978', 'A860', 'A80B', 'A935', 'A936'):
            self.assertTrue(routes[op].startswith('pascal.inc:'))
        for op in ('A8A7', 'A8A8', 'A8A9', 'A87E', 'A88B', 'A88C', 'A886', 'A887', 'A88A', 'A851', 'A9B9'):
            self.assertTrue(routes[op].startswith('pascal.inc:'))
        for op in ('A055', 'A039', 'A03B', 'A9C6', 'A9C7'):
            self.assertTrue(routes[op].startswith('register.inc:'))
        for op in ('A01B', 'A023', 'A024', 'A025', 'A029', 'A02A', 'A064', 'A9E1', 'A9E2', 'A9E3', 'A9E4', 'A9EF'):
            self.assertTrue(routes[op].startswith('guest_register.inc:'))
        for k in ('A260', 'ABF9', 'A88F', 'SYS/54'):
            self.assertNotIn(k, routes)


if __name__ == '__main__':
    unittest.main()
