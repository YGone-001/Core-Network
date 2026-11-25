# Copyright (C) 2019 by Sukchan Lee <acetcom@gmail.com>

# This file is part of Open5GS.

# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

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
