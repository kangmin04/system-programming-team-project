#!/bin/sh
# 격리 기능용 AppArmor 프로필을 설치한다. VM에서 한 번만 실행하면 된다.
#   sh tools/install-apparmor.sh
# 지우려면: sudo rm /etc/apparmor.d/safesh && sudo apparmor_parser -R safesh (또는 재부팅)
set -e
cd "$(dirname "$0")"
sudo install -m 644 apparmor/safesh /etc/apparmor.d/safesh
sudo apparmor_parser -r /etc/apparmor.d/safesh
echo "설치했어요. safesh를 다시 실행하면 격리를 쓸 수 있어요."
