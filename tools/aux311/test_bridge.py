"""Check the committed Pascal and register cases and the review boundary around LLVM hints."""
import unittest
from unittest.mock import patch

try:
    import bridge
    import mine
except ModuleNotFoundError as error:
    if error.name == 'yaml':
        raise SystemExit(77)
    raise


def signature(*args):
    return dict(name='Probe', aux='direct', trap=0xa800, executor='C_', args=args)


class BridgeTest(unittest.TestCase):
    def test_generated(self):
        for path, cases in bridge.outputs().items():
            with self.subTest(path=path):
                self.assertEqual(path.read_text(), cases)

    def test_register_outputs(self):
        f = dict(signature(dict(type='LONGINT', register='A0'),
                           dict(type='LONGINT*', register='Out<D0>')),
                 _register='REGISTER_TRAP2', executor=True, aux='custom')
        f['aux-retry'] = True
        code = bridge.adapter(f)
        self.assertNotIn('usp', code)
        self.assertLess(code.index('if (retry)'), code.index('set_reg'))
        self.assertIn('finish(0)', code)
        self.assertEqual(bridge.registers.registration(f),
                         'REGISTER_TRAP2(Probe, 0xA800, void(A0, Out<LONGINT, D0>))')

    def test_private_memory_results(self):
        f = dict(signature(dict(type='Handle', register='A0')),
                 _register='REGISTER_TRAP2', aux='guest', executor=True,
                 executor_extras='ReturnMemErr<D0>')
        self.assertIn('result(*err)', bridge.adapter(f))
        f.update({'return': 'Size', 'returnreg': 'D0'})
        with self.assertRaises(ValueError):
            bridge.adapter(f)
        f['executor_extras'] = 'ReturnMemErrConditional<D0>'
        self.assertIn('sizeResult(guestProbe(', bridge.adapter(f))
        with self.assertRaises(ValueError):
            bridge.adapter(dict(f, aux='direct'))

    def test_register_boundary(self):
        for arg in [dict(type='Handle', register='A0'), dict(type='LONGINT', register='A7'),
                    dict(type='DateTimeRec*', register='A0'), dict(type='LONGINT'),
                    dict(type='Byte*', register='Out<D1>'), dict(type='Ptr', register='A1')]:
            with self.subTest(arg=arg), self.assertRaises(ValueError):
                bridge.adapter(dict(signature(arg), _register='REGISTER_TRAP2',
                                    executor=True, executor_extras='SaveA1D1D2'))
        f = dict(signature(dict(type='ULONGINT*', register='Out<D0>')),
                 _register='REGISTER_TRAP2', executor=True)
        for fields in [dict(executor_extras='ClearD0'), dict(returnreg='D0', **{'return':'OSErr'}),
                       dict(aux='guest'), dict(aux='custom', **{'aux-front': True})]:
            with self.subTest(fields=fields), self.assertRaises(ValueError):
                bridge.adapter(dict(f, **fields))

    def test_resource_menu(self):
        f = signature({'type': 'MenuHandle', 'aux-sync': 'menu'},
                      {'type': 'ResType', 'aux-range': [0x464f4e54, 0x464f4e54]})
        code = bridge.adapter(f)
        self.assertIn('lookup(menus, m.mem.read32(usp + 4))', code)
        self.assertLess(code.index('!= 0x464f4e54'), code.index('C_Probe'))
        self.assertLess(code.index('C_Probe'), code.index('!syncMenu'))
        with self.assertRaises(ValueError):
            bridge.adapter(signature({'type': 'ControlHandle', 'aux-sync': 'menu'}))

    def test_direction(self):
        for direction in ('in', 'out', 'inout'):
            code = bridge.adapter(signature(dict(type='Rect*', direction=direction)))
            self.assertEqual('!read(' in code, direction != 'out')
            self.assertEqual('write(' in code, direction != 'in')
            if direction == 'out':
                self.assertLess(code.index('!m.valid(out0'), code.index('C_Probe'))

    def test_no_implicit_policy(self):
        for arg in [dict(type='Point*'), dict(type='Rect*', direction='guess'),
                    dict(type='StringPtr', direction='inout'), dict(type='void*', direction='in'),
                    dict(type='ControlHandle'), dict(type='ControlHandle', **{'aux-sync': 'text'}),
                    dict(type='INTEGER', register='D0'), dict(type='INTEGER', direction='out'),
                    dict(type='const Rect*', direction='out')]:
            with self.subTest(arg=arg), self.assertRaises(ValueError):
                bridge.adapter(signature(arg))

    def test_reject_other_calling_conventions(self):
        for field in [dict(raw=True), dict(callconv='C'), dict(returnreg='D0'),
                      {'aux-retry': True}, {'aux-typo': True}]:
            with self.subTest(field=field), self.assertRaises(ValueError):
                bridge.adapter(dict(signature(), **field))

    def test_checked_slice(self):
        offset, count = dict(name='start', type='INTEGER'), dict(name='n', type='INTEGER')
        def text(fields):
            return signature({'type': 'Ptr', 'aux-buffer': fields}, offset, count)
        code = bridge.adapter(text(['start', 'n']))
        self.assertLess(code.index('!readText('), code.index('C_Probe(a0.data(), 0, length)'))
        for fields in [[], 'n', ['n', 'n'], ['start', 'missing'], ['start', 'n', 'other']]:
            with self.subTest(fields=fields), self.assertRaises(ValueError):
                bridge.adapter(text(fields))
        with self.assertRaises(ValueError):
            bridge.adapter(signature({'type': 'TEHandle', 'aux-sync': 'replace-text'}))

    def test_private_objects(self):
        f = signature({'type': 'WindowPtr', 'aux-sync': 'idle-window'})
        code = bridge.adapter(f)
        self.assertLess(code.index('updating || !window('), code.index('C_Probe'))
        self.assertLess(code.index('C_Probe'), code.index('syncWindow'))
        with self.assertRaises(ValueError):
            bridge.adapter(signature(dict(type='WindowPtr')))
        with self.assertRaises(ValueError):
            bridge.adapter(signature({'type': 'uint8_t*', 'direction': 'out', 'aux-bytes': 8}))
        code = bridge.adapter(signature(dict(type='EventRecord*', direction='in')))
        self.assertIn('!readEvent(', code)

    def test_duplicate_trap(self):
        f = signature()
        with patch.object(bridge, 'signatures', return_value=[('a', f), ('b', dict(f, name='Other'))]):
            with self.assertRaisesRegex(ValueError, 'duplicate'):
                bridge.outputs()

    def test_mining_is_advisory(self):
        body = '''  %h = getelementptr inbounds i8, ptr %p, i64 2
  %v = load i16, ptr %h, align 2
  store i16 %v, ptr %p, align 2'''
        self.assertEqual(mine.direction('ptr nocapture %p', body), 'inout')
        self.assertIsNone(mine.direction('ptr %p', body))
        self.assertIsNone(mine.direction('ptr nocapture %other', body))
        self.assertEqual(mine.direction('ptr nocapture readonly %p', ''), 'in')
        self.assertEqual(mine.direction('ptr nocapture writeonly %p', ''), 'out')
        f = signature(dict(type='Point*'))
        self.assertEqual(mine.describe(dict(f, aux='custom'), ['inout'], {})['action'], 'custom')
        del f['aux']
        self.assertEqual(mine.describe(f, ['inout'], {})['action'], 'Review signature')
        self.assertNotIn('direction', f['args'][0])
        with self.assertRaises(ValueError):
            bridge.adapter(dict(f, aux='direct'))


if __name__ == '__main__':
    unittest.main()
