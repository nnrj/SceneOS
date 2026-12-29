# User-space automation and desktop review

Run `.\run.ps1` in the project root. Both Terminal and the serial shell
(`.\run.ps1 --console`) can reach the boot-registered user service `aid`.
Networking is optional. Try these commands in SceneOS.

```sh
ai info
ai self
ai --audit calc '(1+2)*7'
ai net
echo hello >/data/a.txt
ai stat /data/a.txt
ai preview /data/a.txt /data/b.txt
ai copy /data/a.txt /data/b.txt
cat /data/b.txt
ai windows
ai open Calculator
```

Choose a fresh destination. Before creating a file or launching an app,
check the caller PID, request ID, full paths or application on the full-screen
review page. Once the button turns green, press Ctrl+Enter or click Allow.
Esc or Deny declines. Plain Enter cannot approve. The serial console lacks
the desktop and refuses mutations. Try `ai --timeout 3 copy /data/a.txt /data/new`
to expire after three seconds. The client accepts 1–60 seconds, default 35.
Desktop review lasts at most 30 seconds. `ai net` returns unavailable without networking.

Press F10 to browse this boot's audit history. Use Up and Down, Home for
the latest entry and Esc to close. `--audit` appends a self-query from
the same client. Each new invocation runs under a new PID. Applications can
choose IDs and retry in one process via the [JSON API](../api/ai-operation-protocol.md).
`ai request` reads one message to EOF, including redirected input. Exit status
0 means success, 1 an action error and 2 a usage, input length or transport error.

```sh
echo '{"protocol":"scene.ai/1","request_id":"n1","action":"system.info","arguments":{}}' | ai request
```

## Acceptance

```powershell
python tools/scenectl.py smoke --shell --cpus 8
python tools/scenectl.py smoke --console --net
python tools/scenectl.py smoke --automation --cpus 2 --lapic-scheduler
python tools/scenectl.py smoke --preset release --automation --usb --pic --tsc-clock
```

- Shell sends real requests for impersonation, forged shutdown, malformed
  encoding, duplicate keys, integer limits, identity, path scope, cached
  replies, audit isolation, pipelines and missing desktop. Check revocation
  and slab reclamation on exit.
- Serial checks JSON arithmetic and the actual network configuration state.
- The graphical test uses an ordinary image. QEMU input exercises denial,
  approval, expiry, F10 history, launch, calculation and exit. Pixel checks
  cover paths, decisions and results. After shutdown the host reads the
  disposable volume to check the tree, responses, both FAT copies and journal.
  Expired writes and stray temporary files fail the test. PNG-capable QEMU
  also saves `build/<preset>/desktop-review.png`.

Private service requests connect the action gateway to the desktop. Each
desktop call has a 500 ms bound. While waiting for human input, the gateway
checks every 50 ms and can serve other readers. File transfers and synchronous
downstream calls can occupy it temporarily. The RAM log does not cover previous
boots. Sustained client abuse and physical machines remain untested.
