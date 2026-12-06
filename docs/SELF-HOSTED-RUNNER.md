# Building the releases on your own machines

Each Release job runs on GitHub's free runners unless a repository variable names a
self-hosted runner's label: `MACOS_RUNNER`, `WINDOWS_RUNNER`, `LINUX_RUNNER`. Delete a
variable to send that job back to GitHub. The jobs still run at the same time, one per runner.

GitHub's Mac has 3 cores. A recent Apple silicon Mac is several times
faster, and its build folder stays between runs, so ccache and the downloads are always warm.

## Safety on a public repository

- Release only runs on pushes to dev, tags and manual runs. Keep it that way: never add a
  `pull_request` trigger to a workflow that can run on the Mac.
- A pull request from a fork can carry its own new workflow file. In Settings > Actions >
  General, set "Approval for running fork pull request workflows" to require approval for all
  external contributors, and never approve a fork's run that touches `.github/workflows`.
- Run the runner under its own macOS user account, so a job can't read your game copies,
  saves or keys. No game files or keys are ever needed for the release build.

## Setup (once)

1. Make a standard macOS user, for example `ghrunner`, and log in as it once. Install Xcode's
   command line tools (`xcode-select --install`). Homebrew must be on its PATH (the workflow
   installs ccache with it).
2. In the repository, Settings > Actions > Runners > New self-hosted runner, pick macOS and
   ARM64, and run the shown commands as `ghrunner`. When `config.sh` asks for labels, add
   `nsd3-mac`. The registration token in those commands lasts one hour.
3. Install it as a service so it starts on its own: `./svc.sh install && ./svc.sh start`.
4. Settings > Secrets and variables > Actions > Variables: add `MACOS_RUNNER` = `nsd3-mac`.

To go back to GitHub's Mac (for example while the Mac is away), delete the variable. With the
variable set and the Mac off, the job waits up to a day for it.

## Windows and Linux on a Windows PC

- Windows job: a runner on Windows itself (Docker can't build it: the job needs Windows).
  Git for Windows must be installed (its bash runs the steps). Labels: `nsd3-win`; variable
  `WINDOWS_RUNNER` = `nsd3-win`. A separate Windows user keeps game copies out of reach.
- Linux job: a runner in an Ubuntu 22.04 Docker container (Docker Desktop with WSL 2), with
  passwordless sudo and git, build-essential, xz-utils, zstd and curl. It must be 22.04: the
  release's sysroot is copied from that machine's own packages. The container is the isolation
  here: it can't see the PC's files unless a folder is mounted into it. Labels: `nsd3-linux`;
  variable `LINUX_RUNNER` = `nsd3-linux`.
- Both can run on the PC at once, alongside the Mac's macOS job.

Docker can't stand in for the Mac's separate user: Docker on a Mac runs Linux, and the macOS
build needs Apple's compiler and frameworks.
