#!/bin/sh
# relhubd behind the shared nginx, as root (CLAUDE.md Rule 26). Run on the
# host, from this bundle:
#
#   sudo ./install.sh <path to the relhubd binary> [publisher public key ...]
#
# Safe to run again. It installs the binary, the publisher keys given, the
# unit and the nginx vhost (as a new file only), opens http in firewalld
# where that runs, and checks that the service answers. The token is yours
# to set first: see README.md.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
binary=${1:?the relhubd binary}
shift
install -d -m 0755 /opt/rio/relhub /etc/rio /etc/rio/relhub-keys.d
install -m 0755 "$binary" /opt/rio/relhub/relhubd
for key in "$@"; do
    install -m 0644 "$key" /etc/rio/relhub-keys.d/
done
command -v restorecon > /dev/null 2>&1 && restorecon -R /opt/rio/relhub /etc/rio/relhub-keys.d || true
if [ ! -f /etc/rio/relhub.env ]; then
    install -m 0600 "$here/relhub.env.example" /etc/rio/relhub.env
fi
if grep -q '^RELHUB_TOKEN=change-me' /etc/rio/relhub.env; then
    echo "set RELHUB_TOKEN in /etc/rio/relhub.env (mode 0600), then run this again" >&2
    exit 1
fi
chmod 0600 /etc/rio/relhub.env
install -m 0644 "$here/relhubd.service" /etc/systemd/system/relhubd.service
systemctl daemon-reload
systemctl enable --quiet relhubd
systemctl restart relhubd
if [ -d /etc/nginx/conf.d ] && [ ! -e /etc/nginx/conf.d/rio-releases.conf ]; then
    install -m 0644 "$here/nginx-releases.conf" /etc/nginx/conf.d/rio-releases.conf
fi
if command -v nginx > /dev/null 2>&1; then
    nginx -t && systemctl reload nginx
fi
if command -v firewall-cmd > /dev/null 2>&1 && firewall-cmd --state > /dev/null 2>&1; then
    firewall-cmd --quiet --permanent --add-service=http && firewall-cmd --quiet --reload
fi
sleep 2
[ "$(curl -s -o /dev/null -w '%{http_code}' http://127.0.0.1:8140/healthz)" = 200 ] || { echo "relhubd did not answer: journalctl -u relhubd" >&2; exit 1; }
ls /etc/rio/relhub-keys.d/*.pub > /dev/null 2>&1 || echo "note: no publisher key in /etc/rio/relhub-keys.d yet; nothing can be published until one is there" >&2
echo "relhubd is serving behind nginx as releases.rio.lan"
