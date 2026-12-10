# tSIP CardDAV plugin

This plugin add "CardDAV" page (similar to "Contacts" page) to tSIP main window.

Requires tSIP 0.4.2+.

## Caller names

For incoming and outgoing calls the number is looked up in the address book and the name is shown by tSIP. Numbers match in `+48...`, `0...` and `00...` forms. Name priority: tSIP phonebook (100) > CardDAV (50) > SIP display name (0).

## Editing

Editor is similar tSIP contact editor: name, three numbers, company, note. Changes are written to the server (PUT with `If-Match`; if the contact was changed elsewhere the server refuses and nothing is overwritten). Saving an edit and deleting ask for confirmation, adding does not. Other vCard properties (EMAIL, PHOTO...) are kept.

## Settings

Settings / Plugins / CardDAV: address book URL (the collection, not the server root; HTTPS recommended), username, password, sync interval,
Password is stored encrypted (DPAPI) in `CardDAV.cfg` in tSIP profile directory.

## Notes

Whole address book is fetched at start and then every sync interval and kept in memory. HTTP(S) Basic authentication only.

## Build

build.bat/build.sh + MinGW 32-bit. tSIP sources are expected in `../tSIP`.
