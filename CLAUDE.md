# Rules for Claude

Owner: Alisher. Talk to him in Russian. Code, commit messages and every document in this repository are in English.

## Working style

- Short and to the point: the answer or the command plus one line of why. No filler, no lists of risks unless asked.
- Never say a task is hard or long. Just do it.
- Plan first, then wait for "ок". Do exactly what was asked and nothing more.
- Do not decide open questions (key behaviour, labels, defaults). Ask. If a request is unclear, ask one question at once instead of guessing.
- Finish with a short report.

## Code

- No comments in the daemon and plugin `.cpp` files. The licence lines at the top of the plugin are the only exception.
- `main` is what runs in the car and is the rollback. Experiments live in branches; the owner decides what is merged.
- Changes go through a branch and a pull request. Never push to `main`.
- Before a pull request: `./build.sh all` and `./build.sh test` must pass.

## Head unit safety

Claude has no access to the head unit. The owner runs every command through `ssh nbt` and sends the output back.

- Nothing unverified goes to the head unit if it could reboot it. A probe is checked offline first and must stop at the first error.
- Every command that starts a process on the head unit comes with the command that stops it, for example `ssh nbt 'slay cpd'`. Ctrl+C does not stop a process there.
- Never start a second `cpd`: two processes on one window take the head unit down. Always `slay cpd` first.
- Never use `shutdown -S reboot`. The head unit restarts only by letting the car sleep.
- Do not touch MME audio routing blindly. Only `detach 4 4` and `attach 4 4` are allowed. Do not use `mmecli` over SSH, it hangs.
- Never unpack plugin files over the loaded library while the HMI runs, and never create a second folder with a manifest inside `Plugins`.

## Where things are

- `docs/ARCHITECTURE.md`: how the daemon and the plugin work.
- `docs/HEAD-UNIT.md`: hardware, paths, switches, install and rollback.
- `docs/BACKLOG.md`: known problems and open work.

Keep this file short. Facts about the project go to `docs/`, not here.
