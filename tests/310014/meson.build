testapp_310014_sources = files('''
    abts-main.c
    epc-test.c
'''.split())

testapp_310014_exe = executable('310014',
    sources : testapp_310014_sources,
    c_args : testunit_core_cc_flags,
    dependencies : libtestapp_dep)

test('310014', testapp_310014_exe, is_parallel : false, suite: 'app')
