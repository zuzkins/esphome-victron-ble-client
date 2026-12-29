# Victron reference documents

The documents belong to Victron Energy and are not included in this repository. `convert.py` downloads them from the original locations and creates searchable Markdown copies on your computer.

## Create the local copies

Install [uv](https://docs.astral.sh/uv/getting-started/installation/). It installs the Python packages that the script needs. Run this command from the repository root.

```sh
uv run docs/victron/convert.py
```

The originals are saved in `docs/victron/originals`, and the Markdown files next to the script. Git ignores both. Later runs reuse the saved originals. Add `--download` to fetch the current versions.

| Local file | Contents | Original |
|---|---|---|
| `reg-info.md` | Register IDs, names and types | [PDF](https://communityarchive.victronenergy.com/storage/attachments/reg-info.pdf) |
| `BlueSolar-HEX-protocol.md` | MPPT registers with scales, units, codes and bit masks | [PDF](https://www.victronenergy.com/upload/documents/BlueSolar-HEX-protocol.pdf) |
| `Orion-XS-HEX-protocol.md` | DC-DC charger registers, including the BLE capability bits | [PDF](https://www.victronenergy.com/upload/documents/Orion-XS-HEX-protocol.pdf) |
| `stored-trends-instant-readout.md` | VictronConnect features and supported products | [Web page](https://www.victronenergy.com/media/pg/VictronConnect_app/en/stored-trends---instant-readout.html) |

## Search

Register IDs are written as `0x` followed by four digits. Use `-i` because the HEX protocol documents may mix upper and lower case.

```sh
grep -rniE "0xEDBC|0x0150" docs/victron --include="*.md"
```

A `|` inside a table cell is written as `\|`, for example `MPPT 75\|15`.

## Conversion checks

The script stops with an error if any word of a document is missing from its Markdown copy. This does not prove that every value is in the right table row, so check the original before relying on a value in code. If Victron changes the layout of a document, `convert.py` may need an update.
