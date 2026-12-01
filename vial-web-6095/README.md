# 6095 Vial Web

This directory mirrors the Vial Web build published at `https://vial.rocks/`:

- Vial: `e42622c352b69eff523a467718db487ab9c9cbf2`
- Web: `3749f8dabc6d186f9b17cb75eed64e6bf0e23e16`
- Support: `3bcf423c970300722a04113de1d20c901b177e42`

The 6095 receiver exposes two `FF60:61` WebHID devices. The upstream
`connect()` function silently returns unless exactly one device is selected.
The local `index.html` filters the selected and granted devices and opens the
one whose report ID 0 has 32-byte input and output reports.

Run from this directory:

```sh
python3 serve.py
```

Open `http://127.0.0.1:8766/` in Chrome or another WebHID-capable browser.
