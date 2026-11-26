testapp_volte_sources = files('''
    test-fd-path.h
    test-fd-path.c
    diameter-rx-path.c
    diameter-cx-path.c

    abts-main.c
    bearer-test.c
    session-test.c
    simple-test.c
    rx-test.c
    video-test.c
    cx-test.c
'''.split())

testapp_volte_exe = executable('volte',
    sources : testapp_volte_sources,
    c_args : [testunit_core_cc_flags,
        '-DFD_EXT_DIR="@0@"'.format(build_subprojects_freeDiameter_extensions_dir)],
    dependencies : libtestepc_dep)

test('volte', testapp_volte_exe, is_parallel : false, suite: 'epc')
