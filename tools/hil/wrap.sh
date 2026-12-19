# wrap.sh, sourced by the board scripts: sets RIO_HIL_WRAP when it is not set.
#
# The board's addresses (192.168.86.x) are the home network's. On any other
# network they are whatever that network makes of them, so from there every
# board tool goes through at_home.py and the VPN. This machine is at home when
# it has an address of that network. Set RIO_HIL_WRAP (it may be empty) to
# decide otherwise.
if [ -z "${RIO_HIL_WRAP+set}" ]; then
    if ip -4 -o addr 2> /dev/null | grep -q ' 192\.168\.86\.'; then
        RIO_HIL_WRAP=""
    else
        RIO_HIL_WRAP="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/at_home.py"
    fi
fi
export RIO_HIL_WRAP
