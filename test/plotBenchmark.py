#!/usr/bin/env python3
"""Plot RCube benchmark routes and diagnostics from results/<step>_<sectors>."""
import argparse
import json
import math
from pathlib import Path
import matplotlib.pyplot as plt
from matplotlib.patches import Rectangle

NAMES = ['COG radial', 'COG VMC', 'VMG radial', 'VMG VMC',
         'Hybrid radial', 'Hybrid VMC']


def load(path):
    data = json.loads(path.read_text())
    routes = [(name, r) for name, r in data.items()
              if isinstance(r, dict) and r.get('track')]
    if len(routes) != 1:
        raise ValueError(f'{path}: expected one boat with a track')
    name, r = routes[0]
    keys = [k.strip() for k in r['comment'].strip('[]').split(',')]
    r['columns'] = {k: [row[i] for row in r['track']]
                    for i, k in enumerate(keys)}
    return r


def distance(lat, lon, dest_lat, dest_lon):
    a, b = map(math.radians, (lat, dest_lat))
    h = math.sin((b-a)/2)**2 + math.cos(a)*math.cos(b)*math.sin(math.radians(dest_lon-lon)/2)**2
    return 2*3440.065*math.asin(math.sqrt(min(1, max(0, h))))


def duration(seconds):
    d, s = divmod(int(seconds), 86400)
    h, s = divmod(s, 3600)
    m, s = divmod(s, 60)
    return f'{d}d {h:02}:{m:02}:{s:02}'


def plot(folder, args):
    routes = [(i, load(folder / f'algo{i}.json')) for i in args.algos
              if (folder / f'algo{i}.json').is_file()]
    if not routes:
        raise ValueError(f'No selected routes in {folder}')
    step, sectors = folder.name.split('_')
    title = f'{int(step)/60:g} min / {sectors} sectors'
    fig, ax = plt.subplots(figsize=(11, 7))
    fig.suptitle(title)
    if args.zone:
        west, east, south, north = args.zone
        ax.add_patch(Rectangle((west, south), east-west, north-south,
                     alpha=.18, label='Nominal low wind area'))
    all_lat = []
    print(f'\n{title}\nAlgo  Duration           Dist NM    Calc s   Reached')
    for i, r in routes:
        c = r['columns']
        all_lat.extend(c['lat'])
        ax.plot(c['lon'], c['lat'], color=f'C{i-1}', label=f'{i} {NAMES[i-1]} | {duration(r["duration"])}')
        print(f'{i:4}  {duration(r["duration"]):17} {r["totDist"]:8.2f} {r["calculationTime"]:9.4f}   {r["destinationReached"]}')
    r = routes[0][1]
    c = r['columns']
    dest = r['lastPointInfo']
    ax.scatter([c['lon'][0], dest['lonDest']], [c['lat'][0], dest['latDest']], marker='o', color='black', zorder=5)
    for label, x, y in [('Start', c['lon'][0], c['lat'][0]), ('Finish', dest['lonDest'], dest['latDest'])]:
        ax.annotate(label, (x,y), xytext=(5,7), textcoords='offset points')
    ax.set_aspect(1/max(.05, math.cos(math.radians(sum(all_lat)/len(all_lat)))))
    ax.set(xlabel='Longitude (deg)', ylabel='Latitude (deg)')
    ax.grid(alpha=.25); ax.legend(fontsize=9); fig.tight_layout()
    figs = [('routes', fig)]
    if args.details:
        for field, ylabel in [('remaining','Distance to destination (NM)'), ('tws','TWS (kn)'), ('sog','SOG (kn)'), ('twa','Absolute TWA (deg)'), ('cumulative','Cumulative distance (NM)')]:
            fig, ax = plt.subplots(figsize=(11,5))
            for i, r in routes:
                c = r['columns']; t = [v/3600 for v in c['t']]
                if field == 'remaining':
                    dest = r['lastPointInfo']; y = [distance(a,b,dest['latDest'],dest['lonDest']) for a,b in zip(c['lat'],c['lon'])]
                elif field == 'cumulative':
                    y = [0.0]
                    for d in c['dist'][:-1]: y.append(y[-1]+d)
                elif field == 'twa': y = [abs(v) for v in c[field]]
                else: y = c[field]
                ax.plot(t,y,color=f'C{i-1}',label=f'{i} {NAMES[i-1]}')
            ax.set(title=title,xlabel='Elapsed time (h)',ylabel=ylabel)
            ax.grid(alpha=.25); ax.legend(fontsize=9); fig.tight_layout()
            figs.append((field,fig))
    if args.save:
        args.save.mkdir(parents=True,exist_ok=True)
        for name, fig in figs:
            fig.savefig(args.save / f'{folder.name}_{name}.png',dpi=150)
    if args.no_show:
        for _, fig in figs: plt.close(fig)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('config', nargs='*', help='Configurations, e.g. 3600_720; default: all')
    p.add_argument('--root', type=Path, default=Path('results'))
    p.add_argument('--algos', nargs='+', type=int, choices=range(1,7), default=list(range(1,7)))
    p.add_argument('--zone', nargs=4, type=float, metavar=('WEST','EAST','SOUTH','NORTH'))
    p.add_argument('--petole', action='store_true', help='Use the benchmark low wind rectangle')
    p.add_argument('--details', action='store_true', help='Also plot time series')
    p.add_argument('--save', type=Path, metavar='DIR', help='Save PNG files')
    p.add_argument('--no-show', action='store_true', help='Do not open windows (requires --save)')
    args = p.parse_args()
    if args.no_show and not args.save: p.error('--no-show requires --save')
    if args.petole and args.zone: p.error('Choose --petole or --zone')
    if args.petole: args.zone = [-31,-27,28,32]
    if args.zone and not (args.zone[0]<args.zone[1] and args.zone[2]<args.zone[3]): p.error('Invalid zone bounds')
    try:
        folders = [args.root / name for name in args.config] if args.config else sorted((f for f in args.root.iterdir() if f.is_dir() and len(f.name.split('_'))==2 and all(s.isdigit() for s in f.name.split('_'))), key=lambda f: tuple(map(int,f.name.split('_'))))
        if not folders: raise ValueError('No benchmark configurations found')
        for folder in folders: plot(folder,args)
    except (OSError, ValueError, KeyError, IndexError, TypeError) as e:
        p.exit(1,f'Error: {e}\n')
    if not args.no_show: plt.show()


if __name__ == '__main__':
    main()
