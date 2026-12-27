# Using an AI assistant

mochiOnSpeed is a good tool for an AI: every step is one command, every answer is short text or a picture, and the
emulator says without doubt whether an idea was faster. The assistant brings the ideas, the search does the trying.

You need your own assistant and account. mochiOnSpeed contains no AI, sends nothing anywhere and works without one.

## In the terminal

```
./mos ai mygame "reach the end of level 1 as fast as possible"
```

This starts the first one it finds of Claude Code, Codex and Gemini CLI, in this folder, with your goal and the hint to
read [AGENTS.md](../AGENTS.md). `with=codex` chooses one. It asks you before it runs commands, as you have set it up.

Any other assistant that can run commands works as well. Open it in this folder and paste the output of:

```
./mos ai mygame "reach the end of level 1 as fast as possible" --print
```

## In an app: the MCP server

Apps without a terminal can connect to `./mos mcp`. It offers these tools:

| | |
|---|---|
| start | `guide`, `games`, `new_game`, `notes` |
| understand the game | `guess`, `try_inputs`, `values`, `find`, `watch`, `picture` |
| search | `config`, `fast`, `search`, `progress`, `stop` |
| result | `check`, `export` |

Claude Code and Codex:

```
claude mcp add mochionspeed -- /path/to/mochiOnSpeed/mos mcp
codex mcp add mochionspeed -- /path/to/mochiOnSpeed/mos mcp
```

Apps with a settings file, for example Claude Desktop or Cursor:

```json
{
  "mcpServers": {
    "mochionspeed": { "command": "/path/to/mochiOnSpeed/mos", "args": ["mcp"] }
  }
}
```

A search runs in the background while the assistant goes on. When the app closes the server, the search stops too;
`resume` goes on from the last saved step.

## Good requests

- "Reach the first pit in mygame as fast as possible. Then try if you can save one more frame."
- "The search is stuck at the ladder in room 3. Look at the pictures and find out why."
- "Which address is the timer of the boss? Prove it."
- "Make a table of all parts with their frame counts, and work on the weakest one for an hour."

Small goals work better than "beat the whole game". Go through the game part by part.

## Good to know

- An assistant can be wrong. A result is real when `./mos check` says so and the movie plays in BizHawk.
- The settings in `game.cfg` are C++ expressions that run on your computer. An assistant with these tools can therefore
  run code. Use one you trust.
- The assistant sees file names, texts and pictures of your game, and sends them to its provider.
- Some sites do not accept runs that were made with AI. Read their rules before you submit one.
