# Resources for the PrusaLink web server

We have assortment of static "files" served by the PrusaLink web server. This
acts as a client-side application and offloads as much processing there.

The application comes from the <https://github.com/prusa3d/Prusa-Link-Web>.
Updating:

* Clone the above repository. The current bundle uses commit
  `a67f306bc878009be0e27864a01a1837e5c4cf06` with the local toolbar changes
  in [chamber-light.patch](chamber-light.patch). Apply the patch with
  `git apply /path/to/chamber-light.patch` in the web checkout.
* Build the `mini` configuration with `npm ci --legacy-peer-deps` and
  `npm run build:mini`.
* Replace the generated HTML, CSS and JavaScript with the files from `dist/`.
* Update the rules in `CMakeLists.txt` one level up.
* The build system will automatically gzip-compress them and embed the results
  in the output.

## Chamber light

On printers with side LEDs, authenticated `GET /api/v1/status` requests
include `printer.chamber_light`, the saved maximum brightness in percent.
The actual light may be dimmer when the printer is idle. The toolbar hides
the controls when the field is absent.

Send an authenticated `PUT /api/v1/chamber/light/{percent}` with an empty
body and a whole number from 0 (off) to 100 (full brightness). For example,
this sets the same brightness setting as the printer menu to 40%.

```sh
curl --digest -u "maker:$PRUSALINK_PASSWORD" -X PUT "http://$PRINTER/api/v1/chamber/light/40"
```

A successful update returns 204. Invalid percentages return 400, unsupported
methods return 405, and printers without side LEDs return 404.
