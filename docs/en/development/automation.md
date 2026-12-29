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

## Offline intent recognition

```sh
ai suggest 'please calculate this'
ai ask 'please calculate this' '6*7'
ai ask 'show me network status'
ai ask 'copy a file' /data/a.txt /data/c.txt
ai ask calculator
```

`suggest` only proposes an action. `ask` follows a proposal with a separate
request ID and explicit operands through the same gateway. Supply expressions
and paths separately. The model receives only the phrase. Copies and launches
still require desktop consent. For `unknown_intent`, use an explicit command.
Missing or extra operands give exit status 2. Both stages share one deadline.

`tools/intent_model.py` builds a deterministic weighted nearest-neighbour index
from 180 English and Chinese training examples in the repository. The build
uses local files. Features include English words, Han characters and adjacent
Han pairs, downweighted by document frequency. Each class takes its highest
weighted Dice similarity in thousandths. Reject scores below 470, margins below
110, vetoed terms such as negation and inputs over 128 features. This classifier
only covers the documented actions. Scores are not calibrated probabilities.
No user phrases or paths are added to training.

Run `python tools/intent_model.py` for 69 separate held-out examples. Require
at least 90% coverage on 40 supported requests, no incorrect routing and all
29 negatives rejected. The first model recognized 37/40, abstained on
“check cpu uptime”, “系统开机时间” and “帮我复制一下文件”, and rejected 29/29
negative examples. This small set cannot establish accuracy on new wording.
The shell test compares guest labels, scores and margins to the reference
for every example. It launches a restricted process via a path with a dot
component and checks denials for redirection, files, devices, spawn and
outbound IPC. Desktop tests follow `ai ask calculator` through consent,
calculation and exit. Serial tests cover Chinese calculation and refusal.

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
