# Xtreme360 Controllers

Generic USB, PlayStation, Switch Pro and Xbox One or Series controllers on an Xbox 360, on a cable. A plug-in for
[Xtreme360](https://github.com/msntsroot/xtreme360).

Controles USB genéricos, de PlayStation, Switch Pro e Xbox One ou Series no Xbox 360, no cabo. Um plug-in do
[Xtreme360](https://github.com/msntsroot/xtreme360/blob/main/README.pt-BR.md).

**In development: no real controller has been tested with it yet.** / **Em desenvolvimento: ainda não foi testado com
nenhum controle real.**

| Controller | Buttons | Rumble |
|---|---|---|
| Xbox One and Series | yes | yes |
| DualShock 4, DualSense | yes | yes |
| DualShock 3, Switch Pro | yes | no |
| Generic USB (HID) | 700 known models, a guess for the rest | no |

Those in Xbox 360 mode don't need it: the launcher already lets them in. Bluetooth doesn't work, as the console has none.

## How it works

| | |
|---|---|
| `driver/usb.c` | Talks to the controllers; tested on a PC against a simulated USB |
| `driver/usbd.c`, `xinput.c`, `detour.c` | Its place in the console's kernel, 17559 only |
| `src/pad` | Reads reports and turns them into an Xbox 360 controller's |
| `tools/database.py` | Makes `src/pad/database.inc` from SDL_GameControllerDB |

It changes the console's memory only, never its files, and puts all back when it's turned off.

```
tools/test.sh       # tests, on the PC
tools/package.sh    # the plug-in, in dist/
```

GPL-3.0 or later ([what it's made of](THIRD_PARTY_NOTICES.md)).

Not affiliated with Microsoft; Xbox is its trademark. / Sem vínculo com a Microsoft; Xbox é marca dela.
