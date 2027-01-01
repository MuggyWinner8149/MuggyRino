# Ask Muggy

Open **Command Palette → Ask Muggy** or choose **Ask Muggy** from the split menu’s **More** section. **Try offline** previews an appearance change and a dashboard without a model connection. Open a chat split first to use that example.

## Models

Choose a provider under **Models**. **List models** loads its current catalog. Type part of a model ID to search or enter an exact ID yourself. **Refresh the list when opening Models** checks the catalog as you browse and keeps your selected model. **Save connection** remembers these choices for this profile.

- **OpenRouter** gives you one connection for models from many providers. It starts with **Free models only** and `openrouter/free`, which lets OpenRouter pick an available free model for each request. Choose a specific `:free` model to pick it yourself. A `~…-latest` alias tracks new versions within its model family. Browsing the public catalog needs no key. To **Ask**, use your own OpenRouter key. Free usage follows OpenRouter's rate limits. If you hit a limit, Ask Muggy shows the error and keeps your choice.
- **ChatGPT plan** uses **Continue with ChatGPT** with eligible accounts. The system browser asks for the account and plan permissions. Return to MuggyRino and list models after approval.
- **OpenAI API**, **Claude**, and **Gemini** accept keys you supply. Use **Save key** to keep a key in the system credential store, or enter it for the current session. A compatible service can also use a key.
- **Compatible / local** works with text Chat Completions APIs. For example, use `http://127.0.0.1:11434/v1` with Ollama or `http://127.0.0.1:1234/v1` with LM Studio when its server is running. Cloud endpoints use HTTPS.

Model inference runs when you click **Ask**. Loading the catalog uses no model requests. OpenRouter's free routes use zero-price caps and stop when the provider reports a limit. Other usage follows your account and chosen model.

## Guardrails

Ask Muggy is a practical chat teammate. It explains what it can preview and takes directions from your request. It treats viewer messages as quotes for context.

- **Prompt only** is the default. To share chat, choose current chat, open splits, or messages after your reading bookmark. Review the exact public rows after recognized credentials have been hidden. For older recordings, use **Local chat history** in the split menu.
- Ask Muggy blocks recognizable credentials in prompts and proposals. Enter provider keys in **Models**.
- Plan actions stay in preview until you click **Apply**. Changes require an allowed action and the same chat split you reviewed. The local tool connection can submit proposals for that split.

## Preview, apply, and undo

A plan can resize chat, change icon and badge sizes, open a workspace, add a literal chat filter, draft a reply in an empty composer, open a dashboard, or prepare a Lua draft or coding brief. The preview lists the actions and shows how a filter matches recent chat. **Apply** runs those actions locally. **Undo last** restores the effects from your open Ask Muggy session when the affected settings still match. The usual composer and moderation tools handle sending and account actions.

- **Recipes** saves or recalls an approved preview. **Capture current setup** collects supported open rooms and selected appearance settings. You can also save a workspace as a native **Workspace Scene**, or create and review a readable palette from a local image. **Export preview** and **Import recipe** let you share portable actions while private drafts stay in your profile.
- Saved recipes appear in the **Command Palette**. In **Settings → Hotkeys**, choose **Preview an Ask Muggy recipe** as a window action and enter the recipe name.
- Dashboards can show recent questions, highlighted messages, first messages, links, and repeated links. Choose whether to include other public rooms in the current window, then double-click a row to open the message. **Export overlay** saves the displayed text as a static HTML browser source.
- **Export Lua draft** saves code and its manifest outside the live Plugins folder. Review the files before installing them. A coding brief can also open a separate Git worktree from a trusted source checkout you choose. Review changes in your usual coding tool and run the project checks before releasing them.

## Local MCP connection

In **Connect**, enable the local session and copy the **Cline** or **OpenCode** configuration into your client’s MCP settings. The settings point to your installed MuggyRino executable. The tools provide the action guide and can submit a proposal for preview. Review and apply it in MuggyRino. Stop the session in the dialog or close Ask Muggy to revoke the connection. Copy a fresh configuration when you start another session.

Pick your provider and model in Cline or OpenCode as usual. Ask it to use the Ask Muggy tools with a request such as `Preview 115% chat text and a recent questions dashboard in MuggyRino.` Review the result in the **Ask** tab. If a preview is already open, clear it before you send the next one. The external tool uses its own model quota.
