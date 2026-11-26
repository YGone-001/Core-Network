testapp_non3gpp_sources = files('''
    test-fd-path.h
    test-fd-path.c
    diameter-swx-path.c
    diameter-s6b-path.c
    gtp-path.c

    s2b-build.c
    s2b-handler.c

    abts-main.c
    epdg-test.c
'''.split())

testapp_non3gpp_exe = executable('non3gpp',
    sources : testapp_non3gpp_sources,
    c_args : [testunit_core_cc_flags,
        '-DFD_EXT_DIR="@0@"'.format(build_subprojects_freeDiameter_extensions_dir)],
    dependencies : libtestepc_dep)

test('non3gpp', testapp_non3gpp_exe, is_parallel : false, suite: 'epc')
