# phone/ - owner phone companion

Planned: the owner's phone is the key. Pairing creates a key pair -
the private key never leaves the phone; the vehicle keeps the public
key. Authorization is challenge-response: the vehicle issues a
one-time challenge, the phone signs it, the vehicle verifies. No
reusable code is ever sent, and verification works locally with no
internet. Working keys rotate under identity-signed certificates
(Ed25519 identity key, X25519 working keys, epoch + expiry).

Labor split: the Android side is Daniel's; the iOS side is carried
with him. One link protocol serves both. Arrives in a later build
chunk.

Update (chunk 4, 2026-11-21): the rotation auth core the apps
will call is built and host-tested. It lives with the rest of
the portable core - `include/rotation.h` + `src/rotation.c`
(phone side: identity keygen, cert create, proof-of-possession
prove; vehicle side: verify) and `include/epoch_store.h` +
`src/epoch_store.c` (the vehicle's durable last-epoch store).
The phone apps themselves are still the later chunk; the split
above is the contract they will be written against.
