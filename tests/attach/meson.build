testapp_attach_sources = files('''
    abts-main.c
    s1setup-test.c
    simple-test.c
    guti-test.c
    auth-test.c
    idle-test.c
    emm-status-test.c
    reset-test.c
    ue-context-test.c
    issues-test.c
    crash-test.c
'''.split())

testapp_attach_exe = executable('attach',
    sources : testapp_attach_sources,
    c_args : testunit_core_cc_flags,
    dependencies : libtestepc_dep)

test('attach', testapp_attach_exe, is_parallel : false, suite: 'epc')
