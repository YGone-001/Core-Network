test5gc_vonr_sources = files('''
    abts-main.c
    qos-flow-test.c
    session-test.c
    simple-test.c
    af-test.c
    video-test.c
'''.split())

test5gc_vonr_exe = executable('vonr',
    sources : test5gc_vonr_sources,
    c_args : testunit_core_cc_flags,
    dependencies : libtest5gc_dep)

test('vonr',
    test5gc_vonr_exe,
    is_parallel : false,
    suite: '5gc')

test5gc_vonr_simple_exe = executable('vonr-simple',
    sources : files('abts-simple-main.c', 'simple-test.c'),
    c_args : testunit_core_cc_flags,
    dependencies : libtest5gc_dep)
test5gc_quota_fixture_exe = executable('quota-fixture',
    sources : files('abts-simple-main.c', 'quota-fixture.c'),
    c_args : testunit_core_cc_flags,
    dependencies : libtest5gc_dep)
