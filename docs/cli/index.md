# Command line

`gw2dat_cli.exe` sits next to `castlemist.exe`. It does most of what the app
does, without a window. It prints JSON, so it works well in scripts.

## Pages, by task

| I want to... | Page |
| --- | --- |
| find out what a file is, or what uses it | [Look things up](lookup.md) |
| save a file, texture or model | [Models and textures](models.md) |
| export a whole map or its sky | [Maps and worlds](maps.md) |
| export a character or NPC | [Characters and NPCs](characters.md) |
| find or export effects | [Effects and skill FX](effects.md) |
| get sounds, music or text | [Sound and text](audio-text.md) |
| make the struct template or the index | [Template and index](template-index.md) |
| scan the whole archive for research | [Research and census](research.md) |

## The basics

Open PowerShell in your Castlemist folder. Save your `Gw2.dat` path once, so
the examples are short:

```powershell
$dat = "C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat"
$tpl = "dumps\packfile\gw2_packfile.json"
.\gw2dat_cli.exe info --dat $dat
```

Most commands take:

| Option | Means |
| --- | --- |
| `--dat <Gw2.dat>` | your archive |
| `--template <gw2_packfile.json>` | the struct template (models and maps need it) |
| `--file-id N` | a file, by its file ID (stays the same after patches) |
| `--base-id N` | a file, by its base ID (can change after patches) |
| `--index N` | a file, by its row (base ID minus 1). On census commands, `--index` is the index database instead. |

## Help

- `gw2dat_cli --help` lists every command, as JSON.
- `gw2dat_cli <command> --help` shows one command's options.
- In the app, **Help > Command-line reference** shows the same list, with an
  example and a Copy button.
- An option a command does not have is left out, and a line on the error
  output says so. Look there if a result is not what you asked for.
- You can run commands from the app too. See
  [Search and commands](../using/search.md#run-a-command-line-command).

## When something is wrong

`problem-report` saves a plain text file about your PC and your data files.
Nothing is sent.

```powershell
.\gw2dat_cli.exe problem-report --out report.txt --dat $dat
```

## Opening the app from the command line

```powershell
.\castlemist.exe "<path to>\Gw2.dat" 2871
```

The second number is a **base ID**. Add `--classic` for the classic window.

**See also:** [`mcp/README.md`](https://github.com/spjinx/castlemist/blob/master/mcp/README.md)
for the MCP servers.
