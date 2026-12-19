# RCube — Sailing weather routing

**RCube** is a sailing weather routing application for passage planning, racing and onboard use. It combines GRIB weather forecasts, boat performance polars and navigational constraints to search for a fast route, with optional intermediate waypoints.

**Try RCube:** [Web application](https://rcube.ddns.net/) · [GRIB and polar files](https://rcube.ddns.net/r3files.html)

## Main features

- **Routing:** isochrones, waypoints, forbidden zones, wind limits, maneuver penalties, sail changes, engine assistance and day/night efficiency.
- **Weather and performance:** NOAA GFS, ECMWF and Météo-France GRIB data, RTOFS currents, multi-sail boat polars and optional wave polars.
- **Route analysis:** ETA, distances, weather and speed graphs, isochrone display, competitor and departure-time comparisons, fixed-heading/TWA simulations and GPX route export.
- **Virtual Regatta:** dedicated GFS-based routing mode, with blending of successive forecasts, stamina and maneuver parameters.
- **Onboard tools:** NMEA GPS/AIS reception, CPA/TCPA monitoring and GPS track recording on the server, independently of the browser.
- **Data management:** GRIB and polar inspection, wind/current GRIB consistency checks, automated downloads and selective synchronization to local installations.

## Routing engine

The engine generates successive reachable positions (isochrones) and retains promising candidates. Its six algorithms use heading sweeps or best-VMG/direct headings, angular sectors or parallel bands, and radial or velocity-made-on-course (VMC) selection.

This is an approximate search, not a proof of global optimality. RCube reports whether the destination was reached and the remaining distance if not. The Web client defaults to a 30-minute routing step; the search resolution is configurable. API time steps and maneuver penalties are expressed in seconds.

## Architecture

| Component | Role |
| --- | --- |
| `r3server` (C) | Routing engine, GRIB decoding, HTTP API, GPS/AIS and track management |
| Web client (`www/`) | HTML, CSS and JavaScript; interactive maps, routing dialogs, polar plots and route reports |
| GRIB tools (`gribget/`) | Weather acquisition and synchronization using C and Python tools |
| NGINX (recommended for remote access) | Static Web content, HTTPS, authentication and reverse proxy |

The Web client supports Windy, OpenStreetMap/OpenSeaMap and local GeoJSON map modes, using Leaflet, SweetAlert2 and Plotly. The local map mode can work without an external map service when the required data and a local RCube server are available.

## Getting started

Linux is the reference platform. The main dependencies are a C compiler, ecCodes and libcurl, with `wgrib2` and Python 3 for selected GRIB workflows.

Build using `csources/ccs`. Configure `routing.yaml`, provide GRIB files and polars, and set the Web client API URL. See the server documentation below for the full setup.

From the configured working directory, start the server:

```sh
./r3server 8080 routing.yaml
```

The server listens on the loopback interface; use a reverse proxy such as NGINX for remote HTTPS access. Do not embed private credentials in client-side configuration.

## HTTP API

Requests are form-encoded HTTP POSTs. Responses usually contain JSON, with text or binary data for some diagnostic and GRIB operations.

Check the running server:

```sh
curl -d 'type=0' http://localhost:8080/
```

Example routing request (with a suitable forecast and configured boat polar):

```sh
curl http://localhost:8080/ \
  -d 'type=1&boat=Demo,47.0,-3.0&waypoints=47.5,-3.0;47.0,-5.0&model=GFS&timeStep=1800&algo=8&isoc=true'
```

Each routing request handles one boat. The API also supports weather queries, polar inspection, GPS/AIS, tracks and GRIB synchronization.

## Documentation

- [Server technical documentation and API reference](https://rcube.ddns.net/doc/r3ServerTechDoc.html) (French)
- [Web client technical documentation](https://rcube.ddns.net/doc/r3ClientTechDoc.html) (English)
- [Routing configuration parameters](https://rcube.ddns.net/doc/docpar.txt)
- [Technical development journal](https://rcube.ddns.net/doc/2026EvolutionTechniques.md) (French)

---

Developed by René Rigault. Documentation updated December 2026.

Weather routing is a planning aid, and AIS is not an autonomous collision-avoidance system. Check route warnings and navigational constraints before using a calculated route.
                                                                                                                                                                                       
