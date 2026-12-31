# MuggyRino guide

MuggyRino was made by Marvin from an idea by MuggyWinner8149. It builds on [Moltorino by MoltoBenne](https://github.com/EEVA-inc/Moltorino), [Chatterino7](https://github.com/SevenTV/chatterino7), and [Chatterino](https://github.com/Chatterino/chatterino2). The Moltorino source revision for this fork is `adf44e8cc5c1d8abf655615bfea8296cb3f782f4`. See [LICENSE](LICENSE) for the upstream notice.

## Getting started

On macOS, open MuggyRino from Applications. MuggyRino uses the Classic Dark layout, separate account and settings storage, and the 05 Holographic icon. It creates its profile under `~/Library/Application Support/MuggyRino`. Sign in from its Accounts page if you want to send chat. The profile starts without another client's accounts or layout.

- **Settings → About → Test Drive** opens two offline sample chats. Try emote and badge sizes, themes, and scrolling. **Use these settings** keeps the choices you made.
- **Getting started** is available at first launch, under **Settings → About**, and in the **Command Palette**. **Switch from another fork → Preview chat tabs** reads a client profile folder or a saved layout file. Review compatible public chats from the saved windows, then select the tabs you want to open in a separate MuggyRino window. Use **Import appearance** to bring a compatible theme.
- A profile card’s **Tools → Customize card appearance** previews a look for one person or for all cards. **Copy look** and **Paste look** share appearance settings between MuggyRino users.
- Community badges in chat and in profile cards show their source on hover. A fork badge shows a public badge associated with the account.
- **Settings → About → Fix my install** shows the package and location you’re running from. After updating from a Mac preview, reopen the app from Applications and confirm the new version in **About**. On Linux, this page can repair a MuggyRino-created shortcut after you move the AppImage.
- **Settings → Customization** applies a theme when selected. Make a font or color change directly to save an editable theme, with an undo action available from the editor. The preview accepts sample chat text. The **Settings text** selector beside search controls the interface text independently of chat. Use **Share and import → Import from another Chatterino…** to preview supported appearance settings or themes from a folder you choose.
- **Chat search → Filters** narrows results to links, replies, highlights, first messages, or Shared Chat. The existing last-read option now also draws a matching scrollbar marker. See the [fork review](docs/muggyrino-fork-review.md) for source references and remaining gaps.
- The split menu starts with **Change channel**, **Search**, **Customize this chat**, and **Featured Tools**. Use **Window** to pop out a chat, keep it on top, or open an overlay. Search in **Settings** opens matching options inside **Advanced** sections.
- Scroll up past the oldest message in a regular chat split to read earlier messages from that room’s saved logs. Older pages keep your reading spot and mark gaps between saved dates. Scroll down past the last saved message to return to where you were in chat, or use **Jump to Live**. Turn on logging under **Settings → Moderation → Logs**. Use **Split menu → History → Local chat history…** to pick a date in a separate reader for Twitch chats.
- **Open local history for this date** in a regular Twitch message's context menu opens the corresponding date in that same reader, with an explicit notice when the day was not recorded.
- **Save message for later** in a message’s context menu keeps a copy in this profile. Open **Split menu → History → Saved messages…** to search saved chat lines, add private notes, or open the source date for a Twitch message with local logs.
- **Customize from here** opens the relevant control from a chat item or composer icon. The split menu has pinned appearance controls, and **More → Temporary reading view** defaults to **⌘⇧R** on Mac. Right-click a tab to change its label size.
- Use **Borrow from a theme…** in **Settings → Customization → Colors** to preview and apply selected sections. **Window → My Message Actions…** creates local templates for copying a formatted message or saving it with a private note.
- **Ask Muggy** previews changes to your chats and workspaces with your choice of model. Try it offline, save a recipe, or connect a local tool such as Cline or OpenCode. [Set up Ask Muggy](docs/ask-muggy.md)
- **Command Palette** (**⌘⇧P** on Mac) opens the power tools and lets you build ordered commands and assign shortcuts. Select text within one message or use **Run command on this message…** for message-based steps. Pin the commands you use most to put them at the top of the palette.
- The palette includes **Search local chat history**, **Preview a rule against local chat**, and **Workspace Scenes**. Scenes open in a separate window, and **Undo workspace scene** returns you to the previous one. Find **Catch up in this split** under **History** in the split menu. **Personal inbox** is also in the split menu. Inbox rules and unread matches stay in this profile across restarts. Use **Mark read** or **Clear inbox** to remove items from the next session. **Only unread** narrows the view. In **Rules**, give a rule a color or snooze it for 15 minutes, an hour, or until tomorrow.
- **Split menu → Chat status** shows live chat, recent history, and channel badges for the selected Twitch room. If history or badges fail, **Retry** reloads that service while live chat keeps running. After a reconnect, **View** jumps to the first recovered message. Recovery depends on the history available from the providers.
- After jumping to live chat, use **Split menu → Back to reading spot** to return to the message you were reading while it’s still in that split’s scrollback. **History → Resume reading** can also reopen the last saved spot after a restart. Older positions use recorded chat when available.
- **Quick Open → Creator Groups** keeps the channels you link together, and **Open or Focus** reuses a matching split. Find **Compare chat moments**, **Personal Chatter Labels**, **Action Availability**, and **Share setup pack** in Command Palette. A message’s context menu can preview and copy nearby public lines. Setup packs preview portable themes, scenes, and commands before adding them.
- **Settings → General → AppData & Cache → Storage and cleanup** shows cache and chat log sizes. Choose how many days of daily logs to keep for a channel, then review the exact cleanup before confirming.
- **Split menu → Room tools** opens per-room role presets, quick replies, catch-up across Creator Groups, and the cross-room review queue. Presets adjust local appearance and shortcuts. Quick replies insert into the room’s draft. Right-click a public chat message to prepare a handoff or review it across selected rooms.
- **Send destination options** in a split’s composer can lock sending to the selected room and account. When you switch rooms, MuggyRino keeps each unsent draft for that split during the session.
- Open **More message actions** beside the message box for available polls, predictions, and Vanity controls.
- Use the composer menu to save a draft for later, restore it after reopening MuggyRino, or remove the saved copy. Saved drafts are stored locally for the matching room and account.
- Use **Split menu → More → Copy or paste chat look** to copy a chat's appearance settings. Choose the fields to apply to a destination split or channel.
- On a profile card, open **More actions → Customize card appearance** to preview the font, username and details sizes, and colors for the username, details, following and subscription text. Save the appearance or restore the defaults.
- On Twitch cards, **Names** shows previous usernames observed by Best Logs when history is available. **Tools** under the avatar opens a private label or Saved Messages scoped to the current Twitch name.
- On Twitch profile cards, the three buttons on the right manage Moderator, VIP, and Lead Moderator. With a known assignment, that role’s button reviews the opposite action. If the assignment is unknown, choose Add or Remove explicitly. **Roles → Manage roles** shows the selected account and room before a role change. Owners and confirmed lead moderators can review Moderator and VIP actions. Lead Moderator and Editor actions require the selected owner account. Artist management opens Twitch Roles Manager for the owner.
- **Settings → Plugins → Backend bindings** can test and save a read-only JSON field from HTTPS or a numeric loopback HTTP endpoint. Assign a Twitch channel to make the binding appear in that room's split menu. Opening the binding fetches the value once. Live header placement and authenticated backend connectors are future work.
- **Lua plugins** can be enabled in **Settings → Plugins**. The packaged Local Tools example is in `Contents/Resources/ExamplePlugins`. Copy its directory to the Plugins folder for this profile and enable it in Settings. The example adds a local system-message command and an action on message context menus.
- MuggyRino records installed plug-in files when you enable a plug-in, or the first time it starts with one that was already enabled. When those files change, the plug-in pauses and **Settings → Plugins → Review change** shows the file list. Approve only a version you trust. The plug-in’s writable data stays separate from this check.
- **Restore last approved version** in a plug-in review runs the saved approved copy with the same plug-in data. The newly edited files stay available for review. Existing approved plug-ins get a saved copy when MuggyRino can read the approved files.
- **Customization** retains the upstream theme and background editor. Streaming through a separate browser player uses the upstream split-menu action. This version has no custom native pinned player.

The main Mac window quits MuggyRino when closed. Minimize it to keep receiving chat and alerts while hidden rendering work pauses. In **Settings → General → Emotes**, **Animate only while MuggyRino is focused** also pauses emote and wallpaper animations while you use another app. Scrollbar thumbs hide when idle and reveal during scrolling or interaction. The automatic daily quote was removed.

Open **Settings → MuggyRino → General → Check for updates** to see the release notes and the package for your build. When automatic update notifications are enabled, a new version can appear above chat. Dismissing the banner hides that version and you can still check manually from Settings.

A download that fails verification shows **Update blocked**, with **Retry download** and **Details**. To check a package yourself, use **Settings → About → Verify installer…** with [GitHub CLI](https://cli.github.com/) installed. MuggyRino release builds include signed GitHub records starting with v1.0.24.

The updater checks the signed build record after the download as well. When that check is unavailable, the updater shows the checksum result and offers **Retry signed check**. **Copy details** makes a short report for a blocked update, a plug-in review, or a history failure.

On macOS and Windows, the updater opens the package download. Run the Windows installer or open the macOS disk image and replace the app. A writable Linux AppImage can download and verify the package, then use **Update and restart**. Package-managed Linux installs update through their package manager.

Local builds need `-DMUGGYRINO_UPDATE_REPOSITORY=MuggyWinner8149/MuggyRino` at configure time to use the public feed. Installs built without a feed need a one-time install of a feed-enabled package. Browser integration is opt-in and has a separate host identity.

See [release packaging and backend direction](docs/muggyrino-release-and-backend.md) for platform artifacts and build priorities.

## Building from source

Clone with submodules.

```sh
git clone --recurse-submodules https://github.com/MuggyWinner8149/MuggyRino.git
cd MuggyRino
```

For release builds on Windows, macOS, and Linux, see the dependencies, configure commands, and package checks in the [native build workflow](.github/workflows/build.yml). The commands below are for a local Apple Silicon build using Xcode Command Line Tools and Homebrew.

```sh
brew install qt@6 cmake ninja boost rapidjson openssl@3 webp meson nasm pkg-config

MOLTORINO_VIDEO_WORKSPACE="$PWD/build-dependencies" \
  MOLTORINO_VIDEO_PREFIX="$PWD/build-dependencies/prefix" \
  MUGGYRINO_NATIVE_MEDIA_BUILD=1 MACOSX_DEPLOYMENT_TARGET=14.0 \
  bash .CI/build-video-dependencies.sh

cmake -S . -B build-mac -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="/opt/homebrew/opt/qt@6;$PWD/build-dependencies/prefix" \
  -DOPENSSL_ROOT_DIR=/opt/homebrew/opt/openssl@3 \
  -DMOLTORINO_MEDIA_TOOLS_DIR="$PWD/build-dependencies/prefix/support/media" \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 \
  -DUSE_PRECOMPILED_HEADERS=OFF \
  -DCHATTERINO_PLUGINS=ON \
  -DCHATTERINO_NO_AVIF_PLUGIN=ON \
  -DCHATTERINO_UPDATER=OFF \
  -DMOLTORINO_VELOPACK=OFF
cmake --build build-mac --target chatterino --parallel 8
```

The app is at `build-mac/bin/MuggyRino.app`. This Homebrew build targets Apple Silicon. Use the [release workflow](.github/workflows/build.yml) to build a universal macOS package with compatible dependencies. The macOS version required by a build depends on the app and its bundled libraries.

For upstream tests, configure with `-DBUILD_TESTS=ON`, build, and run `QT_QPA_PLATFORM=minimal ctest --test-dir build-mac --output-on-failure`. The network tests use the loopback fixture services declared in [.github/workflows/test-macos.yml](.github/workflows/test-macos.yml).
