# net
> Bring DaynaPORT networking up, run DHCP, and join BlueSCSI Wi-Fi.

Settings live in `~/.config/network/interfaces` and `~/.config/network/wifi`. If BlueSCSI is already associated and `mode=` is unset, `net up` uses bluescsi.ini + DHCP. Otherwise it defaults to DHCP Wi-Fi.

- Show interface status:
`net`

- Bring the interface up using saved config:
`net up`

- Request a DHCP lease:
`net dhcp`

- Scan / join BlueSCSI Wi-Fi:
`net wifi scan`
`net wifi join MySSID mypassword`
