# gsync
Sync a Google Drive to a directory

## Sync setup and storage

When GSync starts, choose a destination folder and whether local files should be
stored unencrypted or encrypted. The selected folder and storage mode are saved;
the encryption passphrase is not saved.

In unencrypted mode, synchronized files remain in their normal, directly usable
format. In encrypted mode, file contents are stored in `.gsync` containers and
are not directly openable by other applications. Enter the same passphrase on
each launch and keep it safe: it cannot be recovered. The encryption option is
available only in builds that include libsodium.

Encrypted containers still expose file names and sync metadata. Downloads are
temporarily staged in plaintext before they are encrypted. Changing the storage
mode may replace local synced files with copies from Google Drive; local-only
changes may be lost. When switching to unencrypted mode, existing `.gsync`
containers are left untouched; remove them manually only after confirming the
unencrypted copies are complete.

## Windows installer

The Windows CI workflow produces a `GSync-Windows-Installer` artifact from its
Release build. Download it from the workflow run and launch
`GSync-Setup-0.1-x64.exe` to install GSync for the current user.
