"""
Synthetika 1.9.0 : retouche du fond (background.png, column5.png) pour les nappes et l'arpegiateur.
 - SYNTH ENGINE : le grand potard MIX laisse la place a deux potards (MIX, SWELL) ; le cadre des intervalles passe
   a trois rangees de deux ecrans (INTERVAL, ARP, RATE) ; trois interrupteurs HOLD / DRONE / ARP a cote de ON.
 - GATED REVERB : un interrupteur BLOOM sous TIME (meme piece que TRACK du Ring Mod).
Methode : la plaque SYNTH ENGINE est recalculee a l'identique (memes bruits, memes graines, meme eclairage que
make_art.py), puis recoit l'occlusion ambiante de ses nouvelles pieces ; aucune retouche a la main, aucun raccord.
Usage : patch_190.py <assets_in> <assets_out>
"""
import os, sys, ast
import numpy as np, cv2
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = sys.argv[1]; DST = sys.argv[2]
src = open(os.path.join(HERE, 'make_art.py')).read()
# partie deterministe de make_art.py : geometrie, outils, boitier et plaques (jusqu'a la couche vectorielle)
head = src[:src.index('# ------------------------------------------------------------------ couche vectorielle')]
ns = {'__file__': os.path.join(HERE, 'make_art.py'), '__name__': 'patch'}
sys.argv = [sys.argv[0]]
exec(compile(head, 'make_art', 'exec'), ns)
tree = ast.parse(src)
for node in tree.body:
    if isinstance(node, ast.FunctionDef) and node.name in ('keycap', 'window', 'lightpanel'):
        exec(compile(ast.Module(body=[node], type_ignores=[]), 'make_art', 'exec'), ns)
AS, W, H, FW, FH = ns['AS'], ns['W'], ns['H'], ns['FW'], ns['FH']
xx, yy, shift, sdf_rrect = ns['xx'], ns['yy'], ns['shift'], ns['sdf_rrect']
canvas, inplate = ns['canvas'], ns['inplate']
MODX, MODW, MOD_Y0, MOD_Y1 = ns['MODX'], ns['MODW'], ns['MOD_Y0'], ns['MOD_Y1']

# ------------------------------------------------------------------ geometrie 1.9.0 (unites 1175 x 900)
KNOB_R = 42.0
KNOBS = [(111.24, 325.0), (271.24, 325.0)]                 # MIX, SWELL
KEYS = [(95.24, 441.0), (191.24, 441.0), (287.24, 441.0), (95.24, 509.0), (191.24, 509.0), (287.24, 509.0)]
ROWS = [561.0, 593.0, 625.0]                               # INTERVAL, ARP, RATE
DISP = [(171.0, 48.0), (271.0, 48.0)]                      # centres et largeur des ecrans (deux par rangee)
ARW = 35.0                                                  # ecart centre ecran -> centre fleche
SW_Y = 695.0
PP = [78.24, 145.24, 212.24]                                # HOLD, DRONE, ARP
ON_X = 292.24
PPW, PPH, ONW, ONH = 46.0, 22.0, 66.0, 28.0
KW, KH = 88.0, 34.0

occ = Image.new('L', (W, H), 0)
from PIL import ImageDraw
od = ImageDraw.Draw(occ)
def o_circle(x, y, r): od.ellipse([(x - r) * AS, (y - r) * AS, (x + r) * AS, (y + r) * AS], fill=255)
def o_rect(x, y, w, h, r=4): od.rounded_rectangle([(x - w / 2) * AS, (y - h / 2) * AS, (x + w / 2) * AS, (y + h / 2) * AS], radius=r * AS, fill=255)
for (x, y) in KNOBS: o_circle(x, y, KNOB_R * 1.02)
for (x, y) in KEYS: o_rect(x, y, KW + 8, KH + 8)
for y in ROWS:
    for (cx, w) in DISP:
        o_rect(cx, y, w, 22, 3)
        for xa in (cx - ARW, cx + ARW): o_rect(xa, y, 23, 21)
for x in PP: o_rect(x, SW_Y, PPW, PPH, 3.5)
o_rect(ON_X, SW_Y, ONW, ONH, 3.5)
# GATED REVERB : socle BLOOM (dans la plaque de la colonne 5)
o_rect(1066.508, 430.0, PPW, PPH, 3.5)
om = np.asarray(occ).astype(np.float32) / 255
om_s = shift(om, 1.2 * AS, 1.6 * AS)
ao_map = 1 - 0.40 * cv2.GaussianBlur(om_s, (0, 0), 2.4 * AS) - 0.26 * cv2.GaussianBlur(om_s, (0, 0), 8 * AS)
ao_map = np.where(om > 0.5, 1.0, ao_map)
ao_map *= 1 - 0.22 * cv2.GaussianBlur(inplate, (0, 0), 5 * AS) * (1 - inplate)
edge_in = (1 - cv2.GaussianBlur(inplate, (0, 0), 3.5 * AS)) * inplate
ao_map *= 1 - 0.30 * np.clip(edge_in * 2, 0, 1)
reg = canvas.copy()
reg[..., :3] *= np.clip(ao_map, 0.4, 1)[..., None]
# eclairage a 45 deg (identique a make_art.py)
SRCL = (-260.0 * AS, -260.0 * AS)
dist = np.hypot(xx - SRCL[0], yy - SRCL[1]) / (FH * AS)
lamb = 1.0 / (1.0 + (dist / 0.95) ** 2); lamb = (lamb - lamb.min()) / (lamb.max() - lamb.min())
diag = (xx + yy) / (W + H); sheen = np.exp(-((diag - 0.30) / 0.10) ** 2)
gain = 0.86 + 0.24 * lamb
reg[..., :3] = reg[..., :3] * gain[..., None] + (sheen * 12.0 * (inplate * 0.85 + 0.15))[..., None]

def over(dst, spr, cx_u, cy_u):
    s = spr.astype(np.float32); h_, w_ = s.shape[:2]
    x0 = int(round(cx_u * AS - w_ / 2)); y0 = int(round(cy_u * AS - h_ / 2))
    d = dst[y0:y0 + h_, x0:x0 + w_]; a = s[..., 3:4] / 255
    d[..., :3] = s[..., :3] * a + d[..., :3] * (1 - a)
for y in ROWS:
    for (cx, w) in DISP:
        over(reg, ns['window'](w, 22), cx, y)
        for xa in (cx - ARW, cx + ARW): over(reg, ns['keycap'](18, 16, (226, 222, 214), lit=True, bezel=2.5), xa, y)

bg = np.asarray(Image.open(os.path.join(SRC, 'background.png')).convert('RGBA')).astype(np.float32)
# controle : la plaque recalculee doit coincider avec le fond existant la ou rien ne change (zone des touches)
x0, x1, y0, y1 = int(40 * AS), int(342 * AS), int(400 * AS), int(530 * AS)
diff = np.abs(reg[y0:y1, x0:x1, :3] - bg[y0:y1, x0:x1, :3])
print('ecart plaque recalculee / fond (zone inchangee) : moyen %.2f, max %.1f' % (diff.mean(), diff.max()))
# collage : plaque SYNTH ENGINE entiere (avec la moitie de l'interstice), plus la plaque GATED REVERB
out = bg.copy()
m = np.zeros((H, W), np.float32)
x0p, x1p = int((MODX[0] - 3) * AS), int((MODX[0] + MODW[0] + 3) * AS)
m[int((MOD_Y0 - 3) * AS):int((MOD_Y1 + 3) * AS), x0p:x1p] = 1.0
# les touches ENGINE SELECT restent celles du fond d'origine (identiques)
out[..., :3] = bg[..., :3] * (1 - m[..., None]) + reg[..., :3] * m[..., None]
m5 = np.zeros((H, W), np.float32)
m5[int((430 - 24) * AS):int((430 + 26) * AS), int((1066.508 - 36) * AS):int((1066.508 + 38) * AS)] = 1.0
out[..., :3] = out[..., :3] * (1 - m5[..., None]) + reg[..., :3] * m5[..., None]
col5 = np.asarray(Image.open(os.path.join(SRC, 'column5.png')).convert('RGBA')).astype(np.float32)
cx0, cy0 = int(round(987.5 * AS)), int(round(170.0 * AS))
sub = m5[cy0:cy0 + col5.shape[0], cx0:cx0 + col5.shape[1]]
col5[..., :3] = col5[..., :3] * (1 - sub[..., None]) + reg[cy0:cy0 + col5.shape[0], cx0:cx0 + col5.shape[1], :3] * sub[..., None]
os.makedirs(DST, exist_ok=True)
Image.fromarray(np.clip(out, 0, 255).astype(np.uint8), 'RGBA').save(os.path.join(DST, 'background.png'))
Image.fromarray(np.clip(col5, 0, 255).astype(np.uint8), 'RGBA').save(os.path.join(DST, 'column5.png'))
print('ok')
