# PSPotify: a Spotify remote for PSP-1000

The music plays on your phone. The PSP shows the cover, changes colour with it,
animates an equalizer and controls playback. The equalizer is decorative: the PSP
never receives the audio.

## You need
- PSP-1000 with custom firmware (ARK-4) and its WPA2 support (built in or the wpa2psp plugin)
- Spotify Premium
- Android phone with Termux (get it from F-Droid)

## 1. Spotify app (once)
At developer.spotify.com/dashboard choose Create app, pick "Web API", and add the
redirect URI `http://127.0.0.1:8888/callback`. Copy the Client ID.

## 2. Phone
Copy `phone/bridge.py` to your Downloads folder, then in Termux:

    pkg install python python-pillow
    termux-setup-storage
    cp ~/storage/downloads/bridge.py ~
    python bridge.py

Paste the Client ID, open the link it prints, approve. Note the line it shows
(`auto` followed by your key).

## 3. Build the PSP app (free, on GitHub)
1. Create a repository and upload the `psp` folder.
2. Add file > Create new file, name it `.github/workflows/build.yml`, paste in
   the contents of that file, and commit.
3. Open the Actions tab, wait for the green tick, download the `PSPotify` artifact.

## 4. PSP
1. Put `EBOOT.PBP` and `server.txt` in `ms0:/PSP/GAME/PSPotify/`.
2. In `server.txt`, replace `PASTE_KEY_HERE` with your key.
3. Turn on your phone hotspot (2.4 GHz, WPA2). On the PSP, save it under
   Settings > Network Settings > Infrastructure Mode.
4. Start Spotify and play something, keep Termux running, launch PSPotify.

## Controls
X play/pause, L/R previous/next, Up/Down volume, Select next Wi-Fi profile, Start quit.
Many phones do not let Spotify change their volume; use the phone's buttons then.

## If it does not connect
- Turn off battery optimisation for Termux.
- Using home Wi-Fi, or running bridge.py on a computer? Replace `auto` in
  server.txt with that device's IP address.
- The PSP to phone link is plain HTTP with a key. Use your own hotspot or home network.
