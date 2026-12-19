# Building a Cardputer app with SPKG, start to finish

This is the path an agent follows to turn someone's idea into an app on their Cardputer Zero and in the SPKG
Store. Assume the person **does not read or write code**: you do all of the coding, and they decide what the app
does, try it on the device and approve anything that reaches other people. Served by the `spkg` MCP server as
`get_guide` with topic `start` (resource `spkg://guide/start`).

Read the device runtime guide (`get_runtime_guide`, or `runtime.md` next to this file) before writing app code.
When something goes wrong, check the troubleshooting guide (`get_guide` with topic `troubleshooting`).

## Where things run (read this first)

There are two machines. Keep them apart in everything you do and say.

| | This computer (where the project folder is) | The Cardputer |
| --- | --- | --- |
| Has | The code, git, the `spkg` CLI, the build tools | Only the installed app, the launcher and the SPKG Store |
| Happens here | Editing, every `spkg` command, every build, `git push` | The person opens the app and tries it |
| Never | | Cloning, pulling, building, or running `spkg`. The project is not on the Cardputer. |

A new version gets onto the Cardputer in one of two ways, and both start on this computer:

1. **Directly, over the local network** (no internet or GitHub needed). `spkg run` builds the app here and sends it to
   the Cardputer over SSH, then opens it there. `spkg dev` does the same on every save. MCP: `build_project`, then
   `install_on_device`. First time only: `spkg connect`, also run here.
2. **Through the SPKG server.** Commit and push to the default branch: the server builds every push. Then
   `spkg install --build latest` sends that build to a Cardputer linked to the person's account, and it installs at
   the device's next check-in (no SSH). The person can also press **Install on** with the Cardputer's name on the
   build's page, or turn on **Test on your Cardputer** on the app's page so every new build installs by itself.
   `spkg run --cloud` and `spkg deploy --install` build on the server and then install over SSH.

After a change, either install it yourself (`spkg run`, when your terminal is on the person's computer and can reach
the Cardputer) or tell the person exactly what to do **on their computer**, then what to try on the Cardputer:

- Right: "I rebuilt it and put it on your Cardputer. Open the app and press Enter to hear the new beep."
- Right: "In the project folder on your computer, run `spkg run`. Then try the app on your Cardputer."
- Right: "I pushed the fix. When the server build finishes, run `spkg install --build latest` on your computer."
- **Wrong, never say:** "clone the repo on the Cardputer", "pull on the Cardputer", "run `spkg run` on the
  Cardputer", "build it on the device". Pushing to GitHub is for the server build and the Store, never for the
  Cardputer to fetch.

## Talking with the person

- Use plain words. Say "the app", "your Cardputer", "the Store", "the SPKG website", not "entrypoint", "manifest",
  "framebuffer", "evdev", "scope" or "CI". If a term is unavoidable, explain it in half a sentence.
- One step at a time. When they must do something (create a GitHub repository, link it on the SPKG website, open
  the app on the device), say exactly where to click and what they should see, and wait for them.
- Never ask them to edit code, run a compiler or read a build log. Run commands yourself, read the output yourself,
  and tell them what it means.
- After every change, tell them what they'll notice ("the timer now beeps three times when it ends"), not which
  files changed.
- When they test on the device, ask specific questions: "Do you see the menu? Does F move the selection up? Did
  you hear a beep?"
- Ask before anything that reaches other people (publishing to Beta or Stable, turning on Nightly).

## 1. Understand the idea

Ask at most three short questions, then propose a design and let them correct it:

- What should the app do, in one sentence?
- What do they press, and what happens? (The keyboard has letters, Enter, the arrows on F X Z C with `fn`, and Esc
  on the `` ` `` key.)
- Does it need sound, the microphone, to remember things between runs, the internet, or hardware like the IR blaster or GPIO?

Then show a sketch of the main screen (it's 320×170 pixels, about 26 characters by 10 lines of readable text) and
the key map, in a few lines. Keep the first version small: one or two screens. Things they ask for later go into
the next version.

## 2. Set up the project

1. `whoami` (or `spkg whoami`) checks that you're signed in. If not, the person runs `spkg login` in a terminal; it
   opens the browser.
2. No `spkg.json` yet? Run `spkg init` with an app id like `com.github.<their GitHub login>.<app_name>` (lowercase,
   dots between parts, underscores inside them) and `--template`: `blank` for Python or C, `cardputerzero-official`
   for an LVGL interface. It also registers the app on the SPKG website.
3. `spkg agent install` in the project adds this guidance and the MCP server for agents.

## 3. Pick how to write it

| The app is... | Use |
| --- | --- |
| A tool, timer, counter, quiz, list, simple game, anything mostly text and shapes | **Python** with the standard library: `get_example` `python_app`. Fastest to change, no compiler needed. |
| A polished interface with menus, lists, images and real fonts | **C++ with LVGL**: the `cardputerzero-official` template (`list_templates`). Builds on the SPKG website, or locally with its toolchain. |
| Fast graphics, or very small and quick to start | **C**: `get_example` `c_app`. Needs the arm64 cross compiler, Docker (`spkg run --docker`), or a build on the SPKG website (`spkg run --cloud`). |

When starting from an example, keep the `id` and `name` that `spkg init` wrote in `spkg.json` and take the
example's `entrypoint`, `icon`, `permissions` and `build`.

## 4. Write the app

Every app must:

- **Draw and flush.** Draw to the framebuffer and flush each frame with `FBIOPAN_DISPLAY`, or the screen stays
  blank. The Python example's `Screen` class does it; LVGL does it for you.
- **Read keys** from the keyboard, accept F X Z C as arrows, Enter as OK and Esc (`` ` ``) as back, and **quit on
  Esc** from the main screen.
- **Use readable text**: at least 10 pixels high (the 5×7 font at scale 2). Show the main keys at the bottom of the
  screen.
- **Ask only for the permissions it uses**: `display` and `input` always; `audio` for sound; `storage.app` to save
  anything; `network` and `background` only when really needed (they send a Stable release to review).
- **Save** settings and progress in `$SPKG_DATA_DIR`, and **log** to a file there, so you can find out what
  happened on the device.
- **Record from the microphone through PipeWire** (`pw-record`, 48 kHz mono 16-bit, read in the background) when it
  needs sound input. Recording works on the Cardputer; see the runtime guide.
- **Play sound through PipeWire** (`pw-play`), 48 kHz stereo, loud steady tones. Keep the screen on with the
  ScreenSaver inhibit while something must stay visible.
- Have a **100×100 RGBA PNG icon**, simple and bold. Draw one with a short script if the person has none.

Then:

1. Render a preview PNG on this computer (the Python example: `APP_PREVIEW=frame.png python3 src/app.py`) and show
   it to the person. Adjust layout and colours with them before they need the device.
2. `check_app` runs `spkg validate` plus the checks for every problem earlier apps hit (no screen flush, wrong icon,
   missing permission, wrong CPU type, version and tag mismatch). Fix everything it reports as an error and read
   the warnings.

## 5. Try it on the Cardputer

Everything in this step runs on this computer. The person only opens the app on the Cardputer and tries it.

1. Once per Cardputer, the person runs `spkg connect` in a terminal on their computer (ask them to, with the
   device's address from its Settings, or `cardputer.local`). It sets up SSH key login, installs the SPKG Installer if it's missing and
   remembers the device. The MCP tools can't type passwords, so they need this first.
2. `spkg run` builds the app on this computer and sends it to the Cardputer over SSH, then opens it. With the MCP tools: `build_project`, then
   `install_on_device`, which asks the person to approve the install. No compiler for a C or LVGL app here? `spkg
   run --docker` uses the build server's toolchain in Docker, and `spkg run --cloud` builds the pushed commit on the
   server and installs that. If you can't reach the Cardputer from your terminal, push and send the server build with
   `spkg install --build latest`, or ask the person to run `spkg run` in the project folder on their computer.
3. Ask them to open the app from the launcher and describe what they see, then try each key.
4. Not working? Read `app.log` in the app's data folder over SSH, or ask them to press Esc and try again, and see
   the troubleshooting guide. Fix, then rebuild and reinstall from this computer (step 2), and ask again.

`spkg dev` rebuilds and reinstalls on every save, if you work in a terminal.

## 6. Put it in the Store

1. **GitHub repository.** The SPKG website builds from GitHub. Commit the project (not `out/`, `dist/`, `build/` or
   `.cache/`). Ask the person to create an empty repository on github.com (or create it with `gh repo create` if
   it's signed in), then push.
2. **Link it.** `get_app` gives `portal_url`; the person opens it and links the repository there (only they can).
   `get_project_status` tells you when it's done.
3. **Build on the website.** `start_build` with the pushed commit, then follow `get_build` and `get_build_log`.
4. **Release.** Set `version` in `spkg.json` (for example `0.2.0`) and write what changed in `CHANGELOG.md` under a
   `## 0.2.0` heading (newest version first; for the first release, "- First version." plus what it does is
   enough). Commit, tag exactly `v0.2.0`, and push the tag. That builds, signs and puts the release on Beta with its
   changelog. A tag that doesn't match the version is built but not signed. Without a changelog the release still
   reaches Beta, with a warning, but it can't go to Stable until it has one.
5. **Test from the Store.** The person installs the Beta from the Store on the device (Beta must be on in the
   Store's settings) and tries it.
6. **Store description.** Draft the one line (at most 40 characters, says what the app does) and the description
   (at most 300: what it does and which keys to press), show them with their character counts, and save them with
   `set_store_listing` once the person agrees. If one is too long, rewrite it; never cut it off.
7. **Stable.** When they're happy, they promote the release in the SPKG website (or you do with `promote_release`
   if the token has `releases:write` and they say yes). Stable needs a changelog: check `get_release` first, and if
   it has a `changelog_warning`, show the person a draft and add it with `set_release_changelog` (or `spkg release
   changelog 0.2.0 --file CHANGELOG.md`). The first Stable release of an app is reviewed before it shows in
   everyone's Store.

## 7. Report back

Say in plain words what the app does now, what was tested on the real device and what wasn't, and what (if
anything) the person needs to do next.
