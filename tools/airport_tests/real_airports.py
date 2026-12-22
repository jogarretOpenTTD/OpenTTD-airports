"""Generate ready-made airport layouts copied from real airports, for GetAirportTemplate().

Template space: x runs along the main runways, y across. Runways along x; build N-S real airports
turned a quarter. Each layout is a list of ops applied in order (later ones replace earlier pieces).
Writes C++ case blocks and an ASCII preview of each layout.
"""
import sys

CHARS = {'RWY': 'R', 'TWY': '=', 'GATE': 'G', 'CONC': 'C', 'TERM': 'M', 'CARGO_STAND': 'k', 'CARGO_BLDG': 'B',
         'HGR': 'H', 'HOLDPAD': 'P', 'TOWER': 'W', 'FIRE': 'F', 'DEICE': 'D', 'ROAD': '#'}


class L:
    def __init__(self, name, enum, w, h, doc):
        self.name, self.enum, self.w, self.h, self.doc = name, enum, w, h, doc
        self.ops = []
        self.roles = []

    def r(self, x1, y1, x2, y2, p):
        assert 0 <= x1 < self.w and 0 <= x2 < self.w and 0 <= y1 < self.h and 0 <= y2 < self.h, (self.name, x1, y1, x2, y2, p)
        self.ops.append((x1, y1, x2, y2, p))

    def fill(self, x1, y1, x2, y2, p, holes):
        """Rectangle of p, leaving out the hole rectangles (row by row segments)."""
        for y in range(y1, y2 + 1):
            x = x1
            while x <= x2:
                if any(hx1 <= x <= hx2 and hy1 <= y <= hy2 for hx1, hy1, hx2, hy2 in holes):
                    x += 1
                    continue
                e = x
                while e + 1 <= x2 and not any(hx1 <= e + 1 <= hx2 and hy1 <= y <= hy2 for hx1, hy1, hx2, hy2 in holes):
                    e += 1
                self.r(x, y, e, y, p)
                x = e + 1

    def road_loop(self, x1, y1, x2, y2):
        self.r(x1, y1, x2, y1, 'ROAD'); self.r(x1, y2, x2, y2, 'ROAD'); self.r(x1, y1, x1, y2, 'ROAD'); self.r(x2, y1, x2, y2, 'ROAD')

    def rwy_x(self, y, x1, x2, role, links=None, link_rows=()):
        """Runway along x at row y, with single-tile links on the given rows every few tiles."""
        self.r(x1, y, x2, y, 'RWY')
        self.roles.append((x1, y, role))
        xs = links or list(range(x1, x2, 7)) + [x2]
        for ly in link_rows:
            for x in xs:
                self.r(x, ly, x, ly, 'TWY')

    def rwy_y(self, x, y1, y2, role, links=None, link_cols=()):
        self.r(x, y1, x, y2, 'RWY')
        self.roles.append((x, y1, role))
        ys = links or list(range(y1, y2, 7)) + [y2]
        for lx in link_cols:
            for y in ys:
                self.r(lx, y, lx, y, 'TWY')

    def pier_x(self, y, x1, x2):
        """Concourse along x at row y+1, gates on rows y and y+2."""
        self.r(x1, y, x2, y, 'GATE'); self.r(x1, y + 2, x2, y + 2, 'GATE'); self.r(x1, y + 1, x2, y + 1, 'CONC')

    def pier_y(self, x, y1, y2):
        """Concourse along y at column x+1, gates on columns x and x+2."""
        self.r(x, y1, x, y2, 'GATE'); self.r(x + 2, y1, x + 2, y2, 'GATE'); self.r(x + 1, y1, x + 1, y2, 'CONC')

    def cargo_x(self, y, x1, x2):
        """Cargo stands on rows y and y+3, a two-row cargo building between."""
        self.r(x1, y, x2, y, 'CARGO_STAND'); self.r(x1, y + 3, x2, y + 3, 'CARGO_STAND'); self.r(x1, y + 1, x2, y + 2, 'CARGO_BLDG')

    def grid(self):
        g = [['.'] * self.w for _ in range(self.h)]
        for x1, y1, x2, y2, p in self.ops:
            for y in range(min(y1, y2), max(y1, y2) + 1):
                for x in range(min(x1, x2), max(x1, x2) + 1):
                    if p == 'ROAD' and g[y][x] != '.':
                        continue
                    g[y][x] = CHARS[p]
        return g

    def cpp(self):
        out = [f'\t\tcase AirportTemplate::{self.enum}:', f'\t\t\t/* {self.doc} */', f'\t\t\twidth = {self.w};', f'\t\t\theight = {self.h};', '\t\t\tops.insert(ops.end(), {']
        line = []
        for x1, y1, x2, y2, p in self.ops:
            piece = 'AIRPORT_TEMPLATE_ROAD_OP' if p == 'ROAD' else p
            line.append(f'{{{x1}, {y1}, {x2}, {y2}, {piece}}}')
            if len(line) == 6:
                out.append('\t\t\t\t' + ', '.join(line) + ',')
                line = []
        if line:
            out.append('\t\t\t\t' + ', '.join(line) + ',')
        out.append('\t\t\t});')
        for x, y, role in self.roles:
            out.append(f'\t\t\tops.push_back({{{x}, {y}, {x}, {y}, static_cast<uint8_t>(AIRPORT_TEMPLATE_ROLE_OP | to_underlying(RunwayRole::{role}))}});')
        out.append('\t\t\tbreak;')
        return '\n'.join(out)


layouts = []

# ---------------------------------------------------------------- Memphis (MEM), FedEx World Hub
m = L('Memphis', 'Memphis', 60, 28, 'Memphis (MEM): three parallel runways; the small passenger terminal on the north side, '
      'the FedEx World Hub (four rows of cargo stands round two long sort buildings) between the middle and south runways.')
m.r(1, 2, 58, 3, 'TWY'); m.r(1, 7, 58, 8, 'TWY'); m.r(1, 12, 58, 13, 'TWY'); m.r(1, 18, 58, 19, 'TWY'); m.r(1, 24, 58, 25, 'TWY')
m.rwy_x(0, 2, 57, 'Landing', link_rows=[1])
m.rwy_x(10, 2, 57, 'Takeoff', link_rows=[9, 11])
m.rwy_x(27, 2, 57, 'Landing', link_rows=[26])
m.r(2, 4, 8, 6, 'TERM'); m.pier_x(4, 9, 27)
m.r(28, 4, 58, 6, 'TWY'); m.r(31, 5, 40, 5, 'GATE')
m.r(50, 4, 53, 5, 'HGR'); m.r(44, 5, 44, 5, 'TOWER'); m.r(45, 5, 45, 5, 'FIRE'); m.r(55, 5, 57, 5, 'HOLDPAD')
m.r(1, 14, 9, 17, 'TWY'); m.r(50, 14, 58, 17, 'TWY'); m.r(1, 20, 9, 23, 'TWY'); m.r(50, 20, 58, 23, 'TWY')
m.cargo_x(14, 10, 49); m.cargo_x(20, 10, 49)
m.r(52, 15, 56, 15, 'HOLDPAD'); m.r(52, 21, 56, 21, 'HOLDPAD')
layouts.append(m)

# ---------------------------------------------------------------- Louisville (SDF), UPS Worldport
s = L('Louisville', 'Louisville', 64, 27, 'Louisville (SDF): two parallel runways far apart; between them the passenger terminal '
      'with two concourses at the north end and UPS Worldport, a huge sort building ringed by cargo stands, filling the rest.')
s.r(1, 2, 62, 3, 'TWY'); s.r(1, 23, 62, 24, 'TWY'); s.r(1, 4, 62, 22, 'TWY')
s.rwy_x(0, 2, 61, 'Landing', link_rows=[1])
s.rwy_x(26, 2, 61, 'Takeoff', link_rows=[25])
s.r(2, 8, 5, 18, 'TERM'); s.pier_x(9, 6, 17); s.pier_x(15, 6, 17)
s.r(21, 8, 21, 8, 'TOWER'); s.r(21, 18, 21, 18, 'FIRE')
s.r(30, 8, 53, 8, 'CARGO_STAND'); s.r(30, 18, 53, 18, 'CARGO_STAND'); s.r(29, 9, 29, 17, 'CARGO_STAND'); s.r(54, 9, 54, 17, 'CARGO_STAND')
s.r(30, 9, 53, 17, 'CARGO_BLDG')
s.r(57, 10, 60, 13, 'HGR'); s.r(23, 12, 26, 12, 'HOLDPAD'); s.r(23, 14, 26, 14, 'HOLDPAD')
layouts.append(s)

# ---------------------------------------------------------------- Indianapolis (IND), FedEx hub
i = L('Indianapolis', 'Indianapolis', 62, 28, 'Indianapolis (IND): two parallel runways; the midfield terminal between them with '
      'concourses A and B reaching out either way, and FedEx\'s second-biggest hub (two cargo blocks) at the west end.')
i.r(1, 2, 60, 3, 'TWY'); i.r(1, 24, 60, 25, 'TWY'); i.r(1, 4, 60, 23, 'TWY')
i.rwy_x(0, 2, 59, 'Landing', link_rows=[1])
i.rwy_x(27, 2, 59, 'Takeoff', link_rows=[26])
i.r(30, 9, 35, 18, 'TERM'); i.pier_x(9, 17, 29); i.pier_x(16, 36, 48)
i.cargo_x(5, 3, 13); i.cargo_x(13, 3, 13); i.r(3, 20, 13, 20, 'CARGO_STAND')
i.r(53, 6, 56, 9, 'HGR'); i.r(53, 13, 53, 13, 'TOWER'); i.r(54, 13, 54, 13, 'FIRE'); i.r(53, 17, 57, 17, 'HOLDPAD')
i.r(40, 9, 47, 9, 'CARGO_STAND'); i.r(40, 10, 47, 10, 'CARGO_BLDG')
layouts.append(i)

# ---------------------------------------------------------------- Chicago O'Hare (ORD)
o = L('Chicago', 'Chicago', 70, 40, 'Chicago O\'Hare (ORD): four east-west runways, two north and two south (land on the inner '
      'ones, take off from the outer); the terminal core in the middle with concourses reaching out like fingers both ways, '
      'Terminal 5 to the east, cargo in the south-east.')
o.r(1, 2, 68, 3, 'TWY'); o.r(1, 7, 68, 8, 'TWY'); o.r(1, 31, 68, 32, 'TWY'); o.r(1, 36, 68, 37, 'TWY')
o.r(1, 9, 68, 30, 'TWY')
o.rwy_x(0, 2, 67, 'Takeoff', link_rows=[1])
o.rwy_x(5, 2, 67, 'Landing', link_rows=[4, 6])
o.rwy_x(34, 2, 67, 'Landing', link_rows=[33, 35])
o.rwy_x(39, 2, 67, 'Takeoff', link_rows=[38])
o.r(14, 11, 19, 28, 'TERM')
o.pier_x(11, 20, 35); o.pier_x(16, 20, 33); o.pier_x(21, 20, 31); o.pier_x(26, 20, 29)
o.pier_x(11, 4, 13); o.pier_x(21, 6, 13)
o.r(50, 13, 53, 26, 'TERM'); o.pier_x(13, 54, 63); o.pier_x(24, 54, 63)
o.r(41, 19, 41, 19, 'TOWER'); o.r(42, 19, 42, 19, 'FIRE')
o.r(56, 18, 65, 18, 'CARGO_STAND'); o.r(56, 19, 65, 20, 'CARGO_BLDG')
o.r(64, 9, 67, 12, 'HGR'); o.r(4, 27, 9, 27, 'HOLDPAD'); o.r(40, 28, 48, 28, 'GATE')
layouts.append(o)

# ---------------------------------------------------------------- Dallas/Fort Worth (DFW)
d = L('DallasFortWorth', 'DallasFortWorth', 64, 30, 'Dallas/Fort Worth (DFW): two pairs of runways either side of the '
      'International Parkway spine, which runs down the middle (taxiway bridges cross it at the ends and in the middle); the half-round terminals A, C, E on one side and B, D on the '
      'other, gates all round, cargo and the hangars at the ends.')
d.r(1, 2, 62, 3, 'TWY'); d.r(1, 7, 62, 8, 'TWY'); d.r(1, 21, 62, 22, 'TWY'); d.r(1, 26, 62, 27, 'TWY')
d.fill(1, 9, 62, 13, 'TWY', [(6, 11, 13, 13), (23, 11, 30, 13), (40, 11, 47, 13)])
d.fill(1, 16, 62, 20, 'TWY', [(14, 16, 21, 18), (31, 16, 40, 18)])
d.rwy_x(0, 2, 61, 'Takeoff', link_rows=[1])
d.rwy_x(5, 2, 61, 'Landing', link_rows=[4, 6])
d.rwy_x(24, 2, 61, 'Landing', link_rows=[23, 25])
d.rwy_x(29, 2, 61, 'Takeoff', link_rows=[28])


def half_round_top(L_, x1, x2):  # terminal open to the spine (south), gates round the outside
    L_.r(x1 - 1, 9, x2 + 1, 9, 'GATE'); L_.r(x1 - 1, 10, x1 - 1, 13, 'GATE'); L_.r(x2 + 1, 10, x2 + 1, 13, 'GATE')
    L_.r(x1, 10, x2, 10, 'TERM'); L_.r(x1, 11, x1, 13, 'TERM'); L_.r(x2, 11, x2, 13, 'TERM')


def half_round_bottom(L_, x1, x2):
    L_.r(x1 - 1, 20, x2 + 1, 20, 'GATE'); L_.r(x1 - 1, 16, x1 - 1, 19, 'GATE'); L_.r(x2 + 1, 16, x2 + 1, 19, 'GATE')
    L_.r(x1, 19, x2, 19, 'TERM'); L_.r(x1, 16, x1, 18, 'TERM'); L_.r(x2, 16, x2, 18, 'TERM')


for x1, x2 in ((5, 14), (22, 31), (39, 48)):
    half_round_top(d, x1, x2)
for x1, x2 in ((13, 22), (30, 41)):
    half_round_bottom(d, x1, x2)
d.r(1, 14, 4, 15, 'TWY'); d.r(33, 14, 35, 15, 'TWY'); d.r(59, 14, 62, 15, 'TWY')
for yy in (14, 15):
    d.r(5, yy, 32, yy, 'ROAD'); d.r(36, yy, 58, yy, 'ROAD')
for x1, x2 in ((6, 13), (23, 30), (40, 47)):
    d.r(x1 + 3, 11, x1 + 3, 13, 'ROAD')
for x1, x2 in ((14, 21), (31, 40)):
    d.r(x1 + 3, 16, x1 + 3, 18, 'ROAD')
d.r(54, 9, 60, 9, 'CARGO_STAND'); d.r(54, 10, 60, 11, 'CARGO_BLDG')
d.r(55, 17, 58, 18, 'HGR'); d.r(50, 17, 50, 17, 'TOWER'); d.r(51, 17, 51, 17, 'FIRE'); d.r(2, 17, 6, 17, 'HOLDPAD')
layouts.append(d)

# ---------------------------------------------------------------- Denver (DEN)
n = L('Denver', 'Denver', 72, 50, 'Denver (DEN): a pinwheel of runways round the field, north-south pairs to the west and east '
      'and an east-west runway north and south; the three long midfield concourses A, B and C, and the Jeppesen terminal '
      'south of them.')
n.r(2, 2, 69, 3, 'TWY'); n.r(2, 46, 69, 47, 'TWY'); n.r(2, 2, 3, 47, 'TWY'); n.r(68, 2, 69, 47, 'TWY')
n.r(7, 2, 8, 47, 'TWY'); n.r(63, 2, 64, 47, 'TWY'); n.r(9, 4, 62, 45, 'TWY')
n.rwy_x(0, 14, 57, 'Landing', link_rows=[1])
n.rwy_x(49, 14, 57, 'Takeoff', link_rows=[48])
n.rwy_y(0, 6, 43, 'Takeoff', link_cols=[1])
n.rwy_y(5, 6, 43, 'Landing', link_cols=[4, 6])
n.rwy_y(66, 6, 43, 'Landing', link_cols=[65, 67])
n.rwy_y(71, 6, 43, 'Takeoff', link_cols=[70])
n.pier_x(10, 18, 53); n.pier_x(19, 18, 53); n.pier_x(28, 18, 53)
n.r(26, 37, 45, 41, 'TERM')
n.r(12, 40, 12, 40, 'TOWER'); n.r(13, 40, 13, 40, 'FIRE'); n.r(52, 38, 55, 41, 'HGR')
n.r(56, 34, 61, 34, 'CARGO_STAND'); n.r(56, 35, 61, 35, 'CARGO_BLDG'); n.r(10, 34, 14, 34, 'HOLDPAD')
layouts.append(n)

# ---------------------------------------------------------------- New York JFK
j = L('NewYorkJfk', 'NewYorkJfk', 60, 48, 'New York JFK: two pairs of parallel runways at right angles (like 4L/4R and '
      '13L/13R), not crossing; the Central Terminal Area, a ring of terminals with gates all round its outside and the '
      'road loop and tower inside; cargo and hangars to the north-west.')
j.r(1, 1, 52, 2, 'TWY'); j.r(1, 1, 2, 40, 'TWY'); j.r(1, 39, 52, 40, 'TWY'); j.r(51, 1, 52, 40, 'TWY'); j.fill(3, 3, 50, 38, 'TWY', [(16, 14, 36, 28)])
j.rwy_x(42, 2, 50, 'Landing', links=list(range(2, 50, 6)) + [50], link_rows=[41, 43])
j.r(1, 44, 52, 45, 'TWY')
j.rwy_x(47, 2, 50, 'Takeoff', links=list(range(2, 50, 6)) + [50], link_rows=[46])
j.rwy_y(54, 2, 36, 'Landing', links=list(range(2, 36, 6)) + [36], link_cols=[53, 55])
j.r(56, 1, 57, 45, 'TWY')
j.rwy_y(59, 2, 36, 'Takeoff', links=list(range(2, 36, 6)) + [36], link_cols=[58])
j.fill(13, 11, 39, 31, 'GATE', [(14, 12, 38, 30)]); j.fill(14, 12, 38, 30, 'TERM', [(16, 14, 36, 28)])
j.road_loop(18, 16, 34, 26); j.r(26, 21, 26, 21, 'TOWER')
j.r(5, 5, 11, 5, 'CARGO_STAND'); j.r(5, 6, 11, 7, 'CARGO_BLDG'); j.r(42, 4, 45, 7, 'HGR'); j.r(47, 5, 47, 5, 'FIRE')
j.r(5, 34, 9, 34, 'HOLDPAD')
layouts.append(j)

# ---------------------------------------------------------------- San Francisco (SFO)
f = L('SanFrancisco', 'SanFrancisco', 58, 38, 'San Francisco (SFO): two pairs of runways, landing on the pair along the bay '
      '(28L/28R) and taking off from the other (1L/1R), which stops short of them so departures never cross arrivals; the terminals in an arc on the west side with piers '
      'reaching east, the end-around taxiway round the west ends of the landing runways, cargo to the north.')
f.r(1, 1, 46, 28, 'TWY'); f.r(0, 26, 1, 37, 'TWY'); f.r(1, 36, 46, 37, 'TWY'); f.r(1, 32, 46, 33, 'TWY')
f.rwy_x(30, 2, 57, 'Landing', links=[2, 9, 16, 23, 30, 37, 44], link_rows=[29, 31])
f.rwy_x(35, 2, 57, 'Landing', links=[2, 9, 16, 23, 30, 37, 44], link_rows=[34, 36])
f.r(47, 1, 48, 28, 'TWY'); f.r(52, 1, 53, 28, 'TWY')
f.rwy_y(50, 0, 27, 'Takeoff', links=[2, 8, 14, 20, 26], link_cols=[49, 51])
f.rwy_y(55, 0, 27, 'Takeoff', links=[2, 8, 14, 20, 26], link_cols=[54])
f.r(2, 3, 5, 26, 'TERM')
for y, x2 in ((4, 16), (9, 20), (14, 22), (19, 20), (24, 16)):
    f.pier_x(y - 1, 6, x2)
f.r(30, 2, 44, 2, 'CARGO_STAND'); f.r(30, 1, 44, 1, 'CARGO_BLDG')
f.r(38, 22, 41, 25, 'HGR'); f.r(30, 12, 30, 12, 'TOWER'); f.r(31, 12, 31, 12, 'FIRE'); f.r(36, 17, 42, 17, 'HOLDPAD')
layouts.append(f)

# ---------------------------------------------------------------- Seattle-Tacoma (SEA)
e = L('Seattle', 'Seattle', 60, 28, 'Seattle-Tacoma (SEA): three parallel runways on the west side (the two nearest the '
      'terminal for landings, the far one for takeoffs); the long main terminal on the east side with concourses A-D '
      'reaching towards the runways, the North and South satellites in front, cargo at the north end.')
e.r(1, 2, 58, 3, 'TWY'); e.r(1, 7, 58, 8, 'TWY'); e.r(1, 12, 58, 22, 'TWY')
e.rwy_x(0, 2, 57, 'Takeoff', link_rows=[1])
e.rwy_x(5, 2, 57, 'Landing', link_rows=[4, 6])
e.rwy_x(10, 2, 57, 'Landing', link_rows=[9, 11])
e.r(8, 23, 46, 25, 'TERM')
for x in (12, 20, 28, 36):
    e.pier_y(x, 16, 22)
e.r(2, 15, 10, 17, 'GATE'); e.r(3, 16, 9, 16, 'CONC')
e.r(44, 15, 52, 17, 'GATE'); e.r(45, 16, 51, 16, 'CONC')
e.r(48, 20, 57, 20, 'CARGO_STAND'); e.r(48, 21, 57, 22, 'CARGO_BLDG')
e.r(1, 23, 4, 26, 'HGR'); e.r(5, 23, 5, 23, 'TOWER'); e.r(6, 23, 6, 23, 'FIRE'); e.r(1, 20, 6, 20, 'HOLDPAD')
layouts.append(e)

# ---------------------------------------------------------------- Las Vegas (LAS)
v = L('LasVegas', 'LasVegas', 58, 48, 'Las Vegas Harry Reid (LAS): an east-west pair of runways along the south and a '
      'north-south pair along the west that cross them, as at the real airport; Terminal 1 with concourses A-C and the '
      'X-shaped D gates in the middle, Terminal 3 to the east.')
v.r(9, 1, 57, 37, 'TWY'); v.r(9, 1, 57, 2, 'TWY'); v.r(9, 41, 57, 42, 'TWY'); v.r(1, 38, 57, 39, 'TWY')
v.rwy_x(40, 1, 57, 'Landing', links=[11, 18, 25, 32, 39, 46, 53, 57], link_rows=[39, 41])
v.rwy_x(45, 1, 57, 'Takeoff', links=[11, 18, 25, 32, 39, 46, 53, 57], link_rows=[44])
v.r(9, 43, 57, 44, 'TWY')
v.r(7, 1, 8, 37, 'TWY')
v.rwy_y(5, 0, 47, 'Landing', links=[2, 9, 16, 23, 30, 37], link_cols=[4, 6])
v.r(2, 0, 3, 37, 'TWY')
v.rwy_y(0, 0, 47, 'Takeoff', links=[2, 9, 16, 23, 30, 37], link_cols=[1])
v.r(18, 4, 30, 6, 'TERM'); v.pier_y(17, 7, 14); v.pier_y(25, 7, 14)
v.r(29, 18, 45, 20, 'GATE'); v.r(36, 13, 38, 27, 'GATE'); v.r(30, 19, 44, 19, 'CONC'); v.r(37, 14, 37, 26, 'CONC')
v.r(44, 4, 52, 6, 'TERM'); v.pier_x(7, 43, 53)
v.r(12, 30, 18, 30, 'CARGO_STAND'); v.r(12, 31, 18, 32, 'CARGO_BLDG'); v.r(50, 28, 53, 31, 'HGR')
v.r(47, 32, 47, 32, 'TOWER'); v.r(48, 32, 48, 32, 'FIRE'); v.r(22, 33, 28, 33, 'HOLDPAD')
layouts.append(v)

# ---------------------------------------------------------------- Orlando (MCO)
c = L('Orlando', 'Orlando', 64, 40, 'Orlando (MCO): four parallel runways, two each side (land on the inner ones); the main '
      'terminal in the middle and its four X-shaped airside satellites at the corners, the new Terminal C to the south.')
c.r(1, 2, 62, 3, 'TWY'); c.r(1, 7, 62, 8, 'TWY'); c.r(1, 31, 62, 32, 'TWY'); c.r(1, 36, 62, 37, 'TWY'); c.r(1, 9, 62, 30, 'TWY')
c.rwy_x(0, 2, 61, 'Takeoff', link_rows=[1])
c.rwy_x(5, 2, 61, 'Landing', link_rows=[4, 6])
c.rwy_x(34, 2, 61, 'Landing', link_rows=[33, 35])
c.rwy_x(39, 2, 61, 'Takeoff', link_rows=[38])
c.r(26, 15, 37, 21, 'TERM')
for cx, cy in ((13, 13), (50, 13), (13, 24), (50, 24)):
    c.r(cx - 5, cy - 1, cx + 5, cy + 1, 'GATE'); c.r(cx - 1, cy - 3, cx + 1, cy + 3, 'GATE')
    c.r(cx - 4, cy, cx + 4, cy, 'CONC'); c.r(cx, cy - 2, cx, cy + 2, 'CONC')
c.r(24, 25, 39, 27, 'GATE'); c.r(25, 26, 38, 26, 'TERM')
c.r(55, 10, 61, 10, 'CARGO_STAND'); c.r(55, 9, 61, 9, 'CARGO_BLDG'); c.r(2, 17, 5, 20, 'HGR')
c.r(31, 23, 31, 23, 'TOWER'); c.r(32, 23, 32, 23, 'FIRE'); c.r(56, 29, 61, 29, 'HOLDPAD')
layouts.append(c)

# ---------------------------------------------------------------- Charlotte (CLT)
t = L('Charlotte', 'Charlotte', 58, 28, 'Charlotte Douglas (CLT): three parallel runways (land on the one each side of the '
      'terminal, take off from the far one); the long main terminal with five concourses A-E fanning out towards the '
      'runway, cargo and hangars at the ends.')
t.r(1, 2, 56, 3, 'TWY'); t.r(1, 4, 56, 20, 'TWY'); t.r(1, 24, 56, 25, 'TWY')
t.rwy_x(0, 2, 55, 'Landing', link_rows=[1])
t.rwy_x(22, 2, 55, 'Landing', link_rows=[21, 23])
t.rwy_x(27, 2, 55, 'Takeoff', link_rows=[26])
t.r(8, 17, 47, 18, 'TERM')
for x, y1 in ((9, 9), (17, 6), (26, 5), (35, 6), (43, 9)):
    t.pier_y(x, y1, 16)
t.r(50, 6, 55, 6, 'CARGO_STAND'); t.r(50, 7, 55, 8, 'CARGO_BLDG'); t.r(2, 6, 5, 9, 'HGR')
t.r(51, 12, 51, 12, 'TOWER'); t.r(52, 12, 52, 12, 'FIRE'); t.r(50, 15, 55, 15, 'HOLDPAD')
layouts.append(t)


if __name__ == '__main__':
    mode = sys.argv[1] if len(sys.argv) > 1 else 'preview'
    if mode == 'preview':
        for lay in layouts:
            print(f'== {lay.name} ({lay.w} x {lay.h})')
            for y, row in enumerate(lay.grid()):
                print(f'{y:2} ' + ''.join(row))
    else:
        print('\n\n'.join(lay.cpp() for lay in layouts))
