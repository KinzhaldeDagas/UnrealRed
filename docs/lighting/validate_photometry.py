"""Checks LightingProperties.json and predicts what it does to every placed lamp.
Run from the repository root: python3 docs/lighting/validate_photometry.py"""
import csv, json, math, statistics as st, collections, sys
db = json.load(open('Content/RedFaction/Lighting/LightingProperties.json'))
errors = []
def need(ok, text):
    if not ok: errors.append(text)
STATUS = {'datasheet', 'datasheet_listing', 'secondary', 'upper_bound'}
for name, l in db['lamps'].items():
    need(l['source'] in db['sources'], f'{name}: unknown source')
    need(l['status'] in STATUS, f'{name}: unknown status')
    need(l['flux_lm'] > 0 and l['source_radius_cm'] > 0, f'{name}: flux and size must be positive')
    if l['watts']: need(l['flux_lm'] / l['watts'] < 220, f'{name}: more lumens per watt than any real lamp')
    r, h = l['source_radius_cm'] / 100, l.get('source_length_cm', 0) / 100
    area = 2 * math.pi * r * h if h else 4 * math.pi * r * r
    # Flux of a diffuse emitter = pi * luminance * area.
    print(f"{name:24} {l['flux_lm']:6} lm {l['flux_lm']/(4*math.pi):7.0f} cd mean {l['flux_lm']/(math.pi*area):10.0f} cd/m2 {l['status']}")
for name, c in db['classes'].items():
    need(c['lamp'] is None or c['lamp'] in db['lamps'], f'{name}: unknown lamp')
for d in db['reference_datasets']: need(d['licence'] and not d['bundled'], f"{d['name']}: licence missing or data bundled")

lux = db['calibration']['authored_unit_illuminance_lux']
def candela(cls, kind, power, reach, length, outer=42.5):
    c = db['classes'][cls]
    # Fill lights are no fixtures and keep the power of a 2.5 m lamp.
    if not c['lamp']: return power * lux * min(reach, 2.5) ** 2 / 12, False
    cd = power * lux * reach ** 2 / 12
    l = db['lamps'][c['lamp']]
    flux = l['flux_lm'] * c['max_lamps']
    if c.get('per_length'): flux *= max(length / (l['source_length_cm'] / 100), 1)
    solid = 2 * math.pi * (1 - math.cos(math.radians(outer))) if kind == 'spot' else 4 * math.pi
    return min(cd, flux / solid), cd > flux / solid
rows = [r for r in csv.DictReader(open('docs/lighting/light_audit.csv')) if r['cls'] != 'off']
by = collections.defaultdict(list)
for r in rows:
    new, capped = candela(r['cls'], r['type'], float(r['authored_intensity']), float(r['range_m']), float(r['tube_length_m']))
    now = float(r['now_candela'])
    if now > 0: by[r['cls']].append((new / now, capped, new))
print('\nclass            lamps  median/now  p95/now  at real-lamp limit  median cd')
for cls, v in sorted(by.items(), key=lambda x: -len(x[1])):
    q = sorted(x[0] for x in v)
    print(f'{cls:14} {len(v):7} {st.median(q):10.2f} {q[int(len(q)*.95)]:9.2f} {sum(x[1] for x in v)/len(v):13.0%} {st.median(x[2] for x in v):15.1f}')
print('\n' + ('\n'.join(errors) if errors else 'Database is consistent.'))
sys.exit(bool(errors))
