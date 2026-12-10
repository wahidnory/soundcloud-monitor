# Changelog

## v0.3.0

- The screen has a look for SoundCloud, for YouTube and for Spotify. Each
  look has its own colors, text alignment, progress bar and idle picture. The
  name of the service is above the title. The screen changes when a track
  starts on another service.
- The helper sends the service with each update, in the new key `src`. The
  helper finds the service from the name of the player or from the address of
  the page.
- A browser extension in `extension/` tells the helper which site makes sound
  in Chrome, Brave and other Chromium browsers. These browsers do not give the
  address to the desktop.
- If more than one player plays, the helper shows the player that started
  last. The helper no longer prefers a SoundCloud tab.
- To get the looks, flash the new board app and restart the helper. A new
  helper also works with an old board app, and an old helper with a new board
  app. The screen then keeps one look.

## v0.2.0

- After 30 seconds without a touch, a button press or a new track, the board
  shows an idle screen: a waveform, the title, the artist and the progress
  bar. The controls come back at a touch, a button press or a new track.
- The bars of the waveform move while a track plays. When no track plays,
  the bars become dots.
- The idle screen moves slowly up and down, so that no pixel of the AMOLED
  display stays on for hours.
- The touch that ends the idle screen does not send a command.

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
