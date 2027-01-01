<img src="resources/icon.png" alt="MuggyRino logo" width="88">

# MuggyRino

A desktop chat app for Twitch, YouTube, Kick, and TikTok. Open chats side by side, give each its own look, and save messages for later.

Made by **Marvin**. Idea by **MuggyWinner8149**.

[Download MuggyRino](https://muggywinner8149.github.io/MuggyRino/) · [User guide](README-MuggyRino.md) · [Report a bug](https://github.com/MuggyWinner8149/MuggyRino/issues/new?template=a_make_a_report.yml) · [Report a security issue](SECURITY.md)

<img src="docs/screenshots/muggyrino-workspace.png" alt="MuggyRino desktop app showing two chat splits in a demo workspace" width="960">

## Downloads

[Latest release notes](https://github.com/MuggyWinner8149/MuggyRino/releases/latest) · [Older releases](https://github.com/MuggyWinner8149/MuggyRino/releases)

| Platform | Download |
| --- | --- |
| **Mac** · Intel or Apple silicon, macOS 12+ | [Universal DMG preview][mac-dmg] |
| **Windows x64** · Windows 10 (1809+) or Windows 11 | [Setup][win-x64-setup] · [Portable ZIP][win-x64-zip] |
| **Windows Arm64** · Windows 11 on Arm | [Setup][win-arm64-setup] · [Portable ZIP][win-arm64-zip] |
| **Linux x86-64** · Ubuntu 22.04 baseline | [AppImage][linux-x64] |
| **Linux Arm64** · Ubuntu 24.04 baseline | [AppImage][linux-arm64] |

On Mac, open the DMG and drag MuggyRino to Applications. macOS may block the preview because it has no Apple notarization. On Windows, run **Setup** or extract the **Portable ZIP** and open `MuggyRino.exe`. Windows may show a publisher warning. On Linux, mark the AppImage executable and open it. Use **AppImage setup** on first launch or from **Settings → About** to add the AppImage to your app menu.

To see the latest release, go to **Settings → MuggyRino → General → Check for updates**. The Mac preview installs manually from its disk image.

[mac-dmg]: https://github.com/MuggyWinner8149/MuggyRino/releases/latest/download/MuggyRino-macos-universal-preview.dmg
[win-x64-setup]: https://github.com/MuggyWinner8149/MuggyRino/releases/latest/download/MuggyRino-windows-x64-setup.exe
[win-x64-zip]: https://github.com/MuggyWinner8149/MuggyRino/releases/latest/download/MuggyRino-windows-x64-portable.zip
[win-arm64-setup]: https://github.com/MuggyWinner8149/MuggyRino/releases/latest/download/MuggyRino-windows-arm64-setup.exe
[win-arm64-zip]: https://github.com/MuggyWinner8149/MuggyRino/releases/latest/download/MuggyRino-windows-arm64-portable.zip
[linux-x64]: https://github.com/MuggyWinner8149/MuggyRino/releases/latest/download/MuggyRino-linux-x86_64.AppImage
[linux-arm64]: https://github.com/MuggyWinner8149/MuggyRino/releases/latest/download/MuggyRino-linux-aarch64.AppImage

## A few favorite tools

- Themes, fonts, and adjustable layouts for individual chats.
- **Test Drive** lets you try themes, badge and emote sizes, and scrolling in sample chats. Open it from **Settings → About**.
- **Reopen closed chat** restores the channel, filters, and read-only mode in the original tab when it’s still open.
- Saved messages, private notes, and search across chat history you’ve recorded locally.
- Twitch profile cards with role controls that show the account and channel before a change.
- A Command Palette for shortcuts, workspace scenes, and chat tools.
- Hover badges to see their name and source. Choose badge sources, adjust their size, or add a personal image in **Settings → General → Advanced → Visible badges**.

The [release guide](docs/muggyrino-release-and-backend.md) covers package compatibility and how to verify a download.

MuggyRino builds on [Moltorino by MoltoBenne](https://github.com/EEVA-inc/Moltorino), [Chatterino7](https://github.com/SevenTV/chatterino7), and [Chatterino](https://github.com/Chatterino/chatterino2). See the [MIT license](LICENSE).

Other clients can read the [MuggyRino badge catalog](resources/muggyrino-badges.json) for badge names, artwork, and the Twitch accounts wearing each public badge.

The MuggyRino repository opened on December 11, 2026 (Pacific time). Older dates beside files and folders come from the upstream commit history.
