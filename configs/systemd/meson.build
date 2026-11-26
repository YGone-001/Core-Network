systemd_conf_in = '''
    xcloud-gnc-mme.service
    xcloud-gnc-sgwc.service
    xcloud-gnc-smf.service
    xcloud-gnc-amf.service
    xcloud-gdg-sgwu.service
    xcloud-gdg-upf.service
    xcloud-gdm-hss.service
    xcloud-gpc-pcrf.service
    xcloud-gsp-nrf.service
    xcloud-gsp-scp.service
    xcloud-gnc-sepp.service
    xcloud-gdm-ausf.service
    xcloud-gdm-udm.service
    xcloud-gpc-pcf.service
    xcloud-gnc-nssf.service
    xcloud-gnc-bsf.service
    xcloud-gdm-udr.service
    xcloud-gnc-ocs.service
'''.split()

foreach file : systemd_conf_in
    configure_file(
            input : file + '.in',
            output : file,
            configuration : conf_data)
endforeach

systemd_conf = '''
    99-xcloud.netdev
    99-xcloud.network        
'''.split()

foreach file : systemd_conf
    configure_file(
            input : file,
            output : file,
            configuration : conf_data)
endforeach
