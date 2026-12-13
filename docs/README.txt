OpenGTA Modern 0.6.1   |   Experimental web player

Extract this archive. In its directory, run Python 3 with
  python3 -m http.server 8080 --bind 127.0.0.1
On Windows use py instead of python3. Open http://127.0.0.1:8080/
Keep that terminal open while playing. Use Ctrl+C to stop the server.
Opening index.html directly will not work. For hosting, serve this directory
over HTTPS with JavaScript and WebAssembly MIME types.

Keep your game files outside the website directory. Select a folder from your
own copy in the player. Browser saves are separate from desktop saves and
may be lost if you clear site data. Use the same browser, address and port.
The player includes its JS source and third-party licenses. No game data.
Module source is at https://github.com/Dj-Frixz/opengta-modern/tree/0.6.1
