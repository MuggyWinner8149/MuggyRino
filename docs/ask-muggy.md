# Ask Muggy

Open **Command Palette → Ask Muggy** or choose **Ask Muggy** from the split menu’s **More** section. **Try offline** previews an appearance change and a dashboard without a model connection. Open a chat split first to use that example.

## Models

Choose **OpenAI API**, **Claude**, **Gemini**, **Compatible / local**, or **ChatGPT plan** under **Models**. Save connections for the providers you use. **List models** checks the provider and fills the picker. You can also enter a model ID.

- **ChatGPT plan** uses **Continue with ChatGPT** with eligible accounts. The system browser asks for the account and plan permissions. Return to MuggyRino and list models after approval.
- **OpenAI API**, **Claude**, and **Gemini** accept keys you supply. Use **Save key** to keep a key in the system credential store, or enter it for the current session. A compatible service can also use a key.
- A local OpenAI-compatible model can use an address such as `http://127.0.0.1:11434/v1` when a local service is running. Cloud endpoints use HTTPS.

Requests run when you click **Ask** or **List models**. Provider charges and plan limits follow your account and chosen model. The normal **Prompt only** setting sends your request without live chat. To use current chat, open splits, or messages after your reading bookmark, choose a context scope and review the exact public rows before you send them. This works on messages currently available in scrollback. For older recordings, use **Local chat history** in the split menu.

## Preview, apply, and undo

A plan can resize chat, change icon and badge sizes, open a workspace, add a literal chat filter, draft a reply in an empty composer, open a dashboard, or prepare a Lua draft or coding brief. The preview lists the actions and shows how a filter matches recent chat. **Apply** runs those actions locally. **Undo last** restores the effects from your open Ask Muggy session when the affected settings still match. The usual composer and moderation tools handle sending and account actions.

- **Recipes** saves or recalls an approved preview. **Capture current setup** collects supported open rooms and selected appearance settings. You can also save a workspace as a native **Workspace Scene**, or create and review a readable palette from a local image. **Export preview** and **Import recipe** let you share portable actions while private drafts stay in your profile.
- Saved recipes appear in the **Command Palette**. In **Settings → Hotkeys**, choose **Preview an Ask Muggy recipe** as a window action and enter the recipe name.
- Dashboards can show recent questions, highlighted messages, first messages, links, and repeated links. Choose whether to include other public rooms in the current window, then double-click a row to open the message. **Export overlay** saves the displayed text as a static HTML browser source.
- **Export Lua draft** saves code and its manifest outside the live Plugins folder. Review the files before installing them. A coding brief can also open a separate Git worktree from a trusted source checkout you choose. Review changes in your usual coding tool and run the project checks before releasing them.

## Local MCP connection

In **Connect**, enable the local session and copy the **Cline** or **OpenCode** configuration into your client’s MCP settings. The settings point to your installed MuggyRino executable. The tools provide the action guide and can submit a proposal for preview. Review and apply it in MuggyRino. Stop the session in the dialog or close Ask Muggy to revoke the connection. Copy a fresh configuration when you start another session.
