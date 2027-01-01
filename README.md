# Xtreme360 Controllers

Generic USB, PlayStation, Switch Pro and Xbox One or Series controllers on an Xbox 360, on a cable. A plug-in for
[Xtreme360](https://github.com/Open-Xtreme-360/open-xtreme360).

Controles USB genéricos, de PlayStation, Switch Pro e Xbox One ou Series no Xbox 360, no cabo. Um plug-in do
[Xtreme360](https://github.com/Open-Xtreme-360/open-xtreme360/blob/main/README.pt-BR.md).

**In development: of these, only a GameSir in Xbox 360 mode was tested.** / **Em desenvolvimento: destes, só um GameSir em
modo Xbox 360 foi testado.**

| Controller | Buttons | Rumble |
|---|---|---|
| Xbox One and Series | yes | yes |
| DualShock 4, DualSense | yes | yes |
| DualShock 3, Switch Pro | yes | no |
| Generic USB (HID) | 700 known models, a guess for the rest | no |
| Others in Xbox 360 mode, such as GameSir | yes | yes |

Bluetooth doesn't work, as the console has none. Plug-ins come turned off: turn this one on in the Plug-ins tab, which takes
a controller that already works. / Os plug-ins vêm desligados: ligue este na aba Plug-ins, usando um controle que já funcione.

## How it works

| | |
|---|---|
| `driver/usb.c` | Talks to the controllers; tested on a PC against a simulated USB |
| `driver/usbd.c`, `xinput.c`, `detour.c`, `unlock.c` | Its place in the console's kernel, 17559 only |
| `src/pad` | Reads reports and turns them into an Xbox 360 controller's |
| `tools/database.py` | Makes `src/pad/database.inc` from SDL_GameControllerDB |

It changes the console's memory only, never its files, and puts all back when it's turned off.

```
tools/test.sh       # tests, on the PC
tools/package.sh    # the plug-in, in dist/
```

GPL-3.0 or later ([what it's made of](THIRD_PARTY_NOTICES.md)).

An independent project, not affiliated with the console's maker. Trademarks belong to their owners. / Projeto independente, sem vínculo com a fabricante do console. As marcas são dos seus donos. [Terms and privacy](https://open-xtreme-360.github.io/open-xtreme360/legal/) / [Termos e privacidade](https://open-xtreme-360.github.io/open-xtreme360/legal/)
