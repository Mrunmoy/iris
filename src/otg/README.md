# OTG protocol

Implements USB-OTG-001 using manifest `USB-2.0`, bundled On-The-Go and Embedded
Host Supplement revision 2.0 version 1.1a, §§5–7 and Tables 4-1, 5-1 and 6-1.
`USB-OTG-2.0-AMEND` identifies the related adopter amendment, not the FSM source.
See `docs/SPEC_MANIFEST.md` for document provenance.

The caller supplies monotonic microseconds and observed PHY inputs. Continuous
session-end, SE0 and peripheral-idle qualification are tracked independently.
SRP sends at most one pulse per request edge and waits up to five seconds for a
session. HNP authorization is enabled by SetFeature and cleared on reset/session
end; ClearFeature is rejected. The FSM is polled, so the caller must step it often
enough to meet maximum timing bounds. Hardware PHY actuation remains external.
