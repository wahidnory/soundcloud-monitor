# Changelog

## v0.1.0

The first release.

- The board shows the track that plays on the computer: title, artist and
  progress.
- Touch buttons and the three board buttons control the player: play or
  pause, next, previous and volume.
- The top right corner shows the battery of the board: the level, a bolt
  while the battery charges, and red text at 15 % or less. Without a battery,
  the screen shows no battery indicator.
- The serial command `battery` gives the battery level, the charge state and
  the USB power state.
- The helper for the computer can install itself as a service that starts at
  every login (`--install`).
