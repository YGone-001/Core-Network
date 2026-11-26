test5gc_registration_sources = files('''
    abts-main.c
    simple-test.c
    guti-test.c
    auth-test.c
    ecc-test.c
    idle-test.c
    dereg-test.c
    identity-test.c
    gmm-status-test.c
    ue-context-test.c
    reset-test.c
    multi-ue-test.c
    crash-test.c
'''.split())

test5gc_registration_exe = executable('registration',
    sources : test5gc_registration_sources,
    c_args : testunit_core_cc_flags,
    dependencies : libtest5gc_dep)

test('registration',
    test5gc_registration_exe,
    is_parallel : false,
    suite: '5gc')
