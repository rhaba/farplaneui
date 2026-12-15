# The input line owns all chat typing

While the input line is on, it is the only place chat is typed: anything the game would put in the game input bar (a search result's "send tell", for one) is redirected into the input line. The SDK has no call that closes the game input bar, so FarplaneUI empties it and sends the game an Escape, and opens the input line only after the bar has closed, since an open input line keeps the keyboard from the game. With the input line turned off, the game input bar works as the game made it.

## Considered Options

- **Mirror the game input bar** (hide its window and draw its text in the chat window): the earlier approach. Typing still went to a hidden game field, and sending lagged.
- **Leave the game input bar alone**: two typing fields with different behaviour, against the point of the input line.
