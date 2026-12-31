# Multiplayer guide

> **Heavily experimental.** Online play is unfinished. It can crash or freeze the game, or draw
> things wrongly, and you lose anything the game has not saved yet. It is off until you turn it on.

Play Sonic Colors alongside friends. Everyone runs their own game, and you see each other as
Sonics in the same stage, each in their own colour. Nobody can affect anyone else's game; you
only see each other.

Every player needs **the same version** of the recomp. Older and newer builds can't see each
other.

## Settings

Open **Settings → Online (experimental)** and tick **Turn on experimental online play**. The
other settings appear once it is on. You can do this in the launcher or in the in-game menu. In-game changes apply the
next time the game starts.

| Setting | What it does |
|---------|--------------|
| Mode | **Host a session** (others join you), **Join a session**, or **Off** |
| Name | Shown above your Sonic in other players' games (up to 15 characters) |
| Host address | Joiners only: the host's address, optionally `address:port` |
| Password | Optional. Only players with the same password can join. Leave it empty for an open session. |
| UDP port | 27020 unless you change it. Host and joiners must use the same one. |
| Your colour | Your marker and your Sonic's fur colour, on every screen including yours. Unticked, a random colour is picked each session and your own Sonic stays blue. |

One player hosts, everyone else joins. Only the host needs any network setup. A session holds the host plus up to 8 players.

## Playing on the same network

For everyone on the same home Wi-Fi or wired network:

1. **Host:** set Mode to **Host a session**. **Your address** shows something like
   `192.168.1.23`. Click **Copy** and send it to the other players.
2. **Everyone else:** set Mode to **Join a session**, paste that into **Host address**, then
   start the game.

## Playing over the internet

The host's router has to let other players reach the game. This takes three steps, and only
the host does them.

### 1. Forward the port on the host's router

Open your router's settings page. It's usually at `192.168.1.1` or `192.168.0.1`; the address
and login are often printed on a sticker on the router.

Find **Port Forwarding**. Some routers call it *Virtual Server*, *NAT* or *Applications*.
Add a rule:

- **Protocol:** UDP
- **External port** and **internal port:** 27020, or the port you set
- **Device / internal IP:** the address shown under **Your address** in the Online tab

Save the rule. Your PC's local address can change, which would break the rule. Many routers
let you reserve an address for your PC (*DHCP reservation* or *static lease*).

### 2. Allow the game through the host's firewall

- **Windows:** the first time you host, Windows asks whether to let the game communicate on
  networks. Allow it on **private networks** at least. If you clicked Cancel, open
  *Windows Security → Firewall & network protection → Allow an app through firewall* and tick
  the game.
- **Linux:** most desktops have no firewall enabled. If you use one, open the UDP port:
  `sudo ufw allow 27020/udp` (ufw), or
  `sudo firewall-cmd --add-port=27020/udp --permanent && sudo firewall-cmd --reload`
  (firewalld).

### 3. Share the host's public address

Search **"what is my IP"** in a browser. Send the number it shows, for example
`203.0.113.45`, to the other players. They put it into **Host address**. If you changed the
port, they add it: `203.0.113.45:27100`.

Your public address can change, often when the router restarts, so check it again before each
session.

## When port forwarding is not possible

Some internet providers share one public address between many customers (*CGNAT*), common on
mobile and some fibre or cable connections. Port forwarding can't work there. A sign of this:
the WAN address on your router's status page doesn't match what "what is my IP" shows.

The workaround is a free **virtual LAN** program, which puts everyone on one private network
over the internet:

- [Tailscale](https://tailscale.com)
- [ZeroTier](https://www.zerotier.com)
- [Radmin VPN](https://www.radmin-vpn.com) (Windows only)

Everyone installs the same one and joins the same network. The host then shares their address
**on that network** (Tailscale shows a `100.x.x.x` address, for example), and joiners use that
as Host address. No port forwarding or public IP is needed.

## Nobody shows up?

- Make sure everyone has the **same build** of the recomp.
- Check that the host's Mode is **Host a session** and everyone else's is **Join a session**.
- Make sure the **port numbers match** everywhere.
- If the host set a **password**, joiners need exactly the same one. The panel says so when it's wrong, or when the session is full.
- Check that the **host address** is right: the local address on the same network, the public
  address over the internet.
- Check the **host's firewall** (step 2).
- Try on the **same network first**. If that works but the internet doesn't, the problem is
  the router's port forwarding or CGNAT.
- Remember that players only see each other **in the same stage**. On different stages, you
  won't see each other.

The netplay panel at the top of the screen shows whether you're hosting or connected, and
lists the other players with their stage and distance.

## Upload speed

The game sends up to 60 updates a second, about 1 Mbit/s for each player you send to. Joiners
upload only to the host. The host also passes everyone's updates on, so it needs far more:
about 1 Mbit/s of upload for 2 players, 10 for 4, and 70 for a full session of 9. If other players stutter
or drop out, let the person with the fastest upload host, or play with fewer people.

## Privacy

Players connect directly to the host, so the host and the joiners see each other's IP
addresses. Only play with people you trust with that, or use a virtual LAN, where only the
virtual address is shared. The game sends only your name, colour, stage, position and
animation.

Set a **password** when hosting over the internet, so only people who know it can join. It
keeps strangers out, but the connection is not encrypted.
