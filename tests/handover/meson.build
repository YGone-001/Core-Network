testapp_handover_sources = files('''
    abts-main.c
    epc-x2-test.c
    epc-s1-test.c
    5gc-xn-test.c
    5gc-n2-test.c
'''.split())

testapp_handover_exe = executable('handover',
    sources : testapp_handover_sources,
    c_args : testunit_core_cc_flags,
    dependencies : libtestapp_dep)

test('handover', testapp_handover_exe, is_parallel : false, suite: 'app')
