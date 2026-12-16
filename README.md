# Weather

Weather for FreeBSD-X, from [wttr.in](https://wttr.in): now, the next hours and
days with rain and wind, sunrise and sunset, in °C or °F, for up to eight places.

One of the places is the desktop's, which the taskbar shows too. The last report of
each place is kept (`~/.freebsdx/weather`), so there's something to see offline.

`tests/make_report.py` writes a made-up report for trying things without the network.

Part of **FreeBSD-X**, a GUI platform for FreeBSD. The full workspace is a
multi-repo project assembled with the [`repo`](https://gerrit.googlesource.com/git-repo)
tool:

```sh
repo init -u https://github.com/freebsd-x/manifest.git
repo sync
```

## License

Released under the MIT License — see [LICENSE](LICENSE).
