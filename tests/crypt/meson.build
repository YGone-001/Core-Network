testunit_crypt_sources = files('''
    aes-test.c
    sha-test.c
    base64-test.c
    ecies-test.c
    abts-main.c
'''.split())

testunit_crypt_exe = executable('crypt',
    sources : testunit_crypt_sources,
    c_args : testunit_core_cc_flags,
    dependencies : libcrypt_dep)

test('crypt', testunit_crypt_exe, is_parallel : false, suite: 'unit')
