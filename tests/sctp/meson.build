testsystem_sctp_sources = files('''
    abts-main.c
    sctp-test.c
'''.split())

testsystem_sctp_exe = executable('sctp',
    sources : testsystem_sctp_sources,
    c_args : testunit_core_cc_flags,
    dependencies : libsctp_dep)

test('sctp', testsystem_sctp_exe, is_parallel : false, suite: 'app')
