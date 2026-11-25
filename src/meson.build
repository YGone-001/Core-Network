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

srcinc = include_directories('.')

# 版本串取值优先级：
#   1) meson 选项 -Dpackage_version=...（交付/打包显式传入，纯版本号，如 R50V208p1）
#   2) 最近 git tag（git describe --tags --abbrev=0，如 R50V208；不含 hash、不含 dirty 标记）
#   3) 回退项目版本（v2.8.0）
package_version = get_option('package_version')
if package_version == ''
    if git.found()
        if meson.version().version_compare('>=0.47.0')
            git_tag = run_command('git', ['describe', '--tags', '--abbrev=0'], check: false)
        else
            git_tag = run_command('git', ['describe', '--tags', '--abbrev=0'])
        endif
        if git_tag.returncode() == 0
            package_version = git_tag.stdout().strip()
        endif
    endif
endif
if package_version == ''
    package_version = 'v' + meson.project_version()
endif

version_conf = configuration_data()
version_conf.set_quoted('OPEN5GS_VERSION', package_version)
configure_file(output : 'version.h', configuration : version_conf)

subdir('mme')
subdir('hss')
subdir('sgwc')
subdir('sgwu')
subdir('pcrf')
subdir('ocs')

subdir('nrf')
subdir('scp')
subdir('sepp')

subdir('udr')
subdir('udm')
subdir('pcf')
subdir('nssf')
subdir('bsf')
subdir('ausf')
subdir('upf')
subdir('smf')
subdir('amf')
