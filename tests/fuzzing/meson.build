lib_fuzzing_engine = get_option('lib_fuzzing_engine')

# All fuzzer sources.
gtp_message_source = files('gtp-message-fuzz.c')
nas_message_source = files('nas-message-fuzz.c')

# Build all executable 
executable(
    'gtp_message_fuzz',
    sources : gtp_message_source,
    c_args : [testunit_core_cc_flags, sbi_cc_flags],
    dependencies : [libgtp_dep],
    link_args: lib_fuzzing_engine
)

executable(
    'nas_message_fuzz',
    sources : nas_message_source,
    c_args : [testunit_core_cc_flags, sbi_cc_flags],
    dependencies : [libnas_eps_dep],
    link_args: lib_fuzzing_engine
)
