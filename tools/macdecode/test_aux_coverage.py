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

    def test_routes(self):
        routes = coverage.routes()
        for k in ('ABF9/47', 'ABF9/46', 'A88F/17', 'A88F/19', 'A260/1', 'A260/7',
                  'SYS/3', 'UI/37', 'A86F', 'A9D2'):
            self.assertIn(k, routes)
        self.assertTrue(routes['A97D'].startswith('pascal.inc:'))
        self.assertTrue(routes['A23C'].startswith('bridge.cpp:'))
        for op in ('A915', 'A916', 'A924', 'A922', 'A923', 'A978', 'A860'):
            self.assertTrue(routes[op].startswith('pascal.inc:'))
        for k in ('A260', 'ABF9', 'A88F', 'SYS/54'):
            self.assertNotIn(k, routes)


if __name__ == '__main__':
    unittest.main()
