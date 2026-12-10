#!/bin/sh
# Test server for the CardDAV plugin: Radicale on 127.0.0.1:5232, user tomek / test123,
# address book "contacts" with the sample vCards in seed/.
#   pip install radicale bcrypt   (or use a venv)
#   python -m radicale --config radicale.cfg   (see README: htpasswd with bcrypt)
set -e
U=http://127.0.0.1:5232/tomek/contacts/
A="-u tomek:test123"
DIR=$(dirname "$0")/seed
curl -s -o /dev/null -w "MKCOL %{http_code}\n" $A -X MKCOL -H "Content-Type: application/xml" --data '<?xml version="1.0"?><C:mkcol xmlns:D="DAV:" xmlns:C="urn:ietf:params:xml:ns:carddav"><D:set><D:prop><D:resourcetype><D:collection/><C:addressbook/></D:resourcetype><D:displayname>Contacts</D:displayname></D:prop></D:set></C:mkcol>' $U
for f in "$DIR"/card*.vcf; do
  uid=$(grep -m1 '^UID:' "$f" | cut -d: -f2)
  curl -s -o /dev/null -w "PUT $uid %{http_code}\n" $A -X PUT -H "Content-Type: text/vcard; charset=utf-8" --data-binary @"$f" "$U$uid.vcf"
done

# second address book for the write tests (SaveContact): created empty, so the counts of "contacts" stay the same
curl -s -o /dev/null -w "MKCOL writes %{http_code}\n" $A -X MKCOL -H "Content-Type: application/xml" --data '<?xml version="1.0"?><C:mkcol xmlns:D="DAV:" xmlns:C="urn:ietf:params:xml:ns:carddav"><D:set><D:prop><D:resourcetype><D:collection/><C:addressbook/></D:resourcetype><D:displayname>Writes</D:displayname></D:prop></D:set></C:mkcol>' http://127.0.0.1:5232/tomek/writes/
