tls_sysconfdir = join_paths(xcloud_sysconfdir, 'tls')
meson.add_install_script(python3_exe, '-c',
        mkdir_p.format(tls_sysconfdir))

tls_security = '''
    ca.crt
    amf.key
    ausf.key
    bsf.key
    hss.key
    mme.key
    nrf.key
    nssf.key
    pcf.key
    pcrf.key
    ocs.key
    scp.key
    smf.key
    udm.key
    udr.key
    amf.crt
    ausf.crt
    bsf.crt
    hss.crt
    mme.crt
    nrf.crt
    nssf.crt
    pcf.crt
    pcrf.crt
    ocs.crt
    scp.crt
    smf.crt
    udm.crt
    udr.crt
    sepp1.key
    sepp1.crt
    sepp2.key
    sepp2.crt
    sepp3.key
    sepp3.crt
'''.split()

foreach file : tls_security
    gen = configure_file(
            input : file,
            output : file,
            configuration : conf_data)
    meson.add_install_script(python3_exe, '-c',
            install_conf.format(gen, tls_sysconfdir))
endforeach
