# Make a problem report

1. Open **Help > Problem report...** while the problem is on the screen.
2. Say what you did and what went wrong. Leave out names, keys and links.
3. Read **Full report**. This is all that will go in the file.
4. Click **Save report...** to make a text file, or **Copy** to paste it.

Nothing is sent. You can attach the file to a bug report yourself.

Your note stays as you wrote it. Folders, links, mail addresses, keys and
account names turn into words like `<user folder>` or `<hidden>`. The app
cannot know other names, so check your note before you share it.

The report lists the app version, your screen and graphics settings, and
which data files match the game. It shows the open viewer, file number
and kinds of errors seen this time. It leaves out full error messages.

After a crash, the status bar points here once. The report can show where
the crash took place in the code. It does not save a copy of memory.

## From a command prompt

`gw2dat_cli problem-report --out report.txt`

Add `--dat Gw2.dat` to check files against a game archive. The command
runs on its own, so it cannot see the open viewer or its errors.
