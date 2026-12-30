#!/bin/sh
# planview behind the shared nginx, as root (CLAUDE.md Rule 26). Run on the
# host, from this bundle:
#
#   sudo ./install.sh <path to the planview binary>
#
# Safe to run again. It installs the binary, the unit and the nginx vhost (as
# a new file only), opens http in firewalld where that runs, and checks that
# the service answers. The repository's clone and the token are yours to
# place first: see README.md.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
binary=${1:?the planview binary}
id rio-planview > /dev/null 2>&1 || useradd --system --home-dir /var/lib/rio/planview --shell /usr/sbin/nologin rio-planview
install -d -m 0755 /opt/rio/planview /etc/rio
install -m 0755 "$binary" /opt/rio/planview/planview
command -v restorecon > /dev/null 2>&1 && restorecon -R /opt/rio/planview || true
if [ ! -f /etc/rio/planview.env ]; then
    install -m 0600 "$here/planview.env.example" /etc/rio/planview.env
    echo "set PLANVIEW_TOKEN in /etc/rio/planview.env, then run this again" >&2
    exit 1
fi
install -m 0644 "$here/planview.service" /etc/systemd/system/planview.service
systemctl daemon-reload
systemctl enable --quiet planview
systemctl restart planview
if [ -d /etc/nginx/conf.d ] && [ ! -e /etc/nginx/conf.d/rio-plan.conf ]; then
    install -m 0644 "$here/nginx-plan.conf" /etc/nginx/conf.d/rio-plan.conf
fi
if command -v nginx > /dev/null 2>&1; then
    nginx -t && systemctl reload nginx
fi
if command -v firewall-cmd > /dev/null 2>&1 && firewall-cmd --state > /dev/null 2>&1; then
    firewall-cmd --quiet --permanent --add-service=http && firewall-cmd --quiet --reload
fi
sleep 2
[ "$(curl -s -o /dev/null -w '%{http_code}' http://127.0.0.1:8088/healthz)" = 200 ] || { echo "planview did not answer: journalctl -u planview" >&2; exit 1; }
echo "planview is serving behind nginx as plan.rio.lan"
