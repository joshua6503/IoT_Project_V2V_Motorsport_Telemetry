"""16x2 LCD (Radox 870-408) + PCF8574T I2C backpack, drawn the same way on both nodes.

The backpack has 4 pins (GND, VCC, SDA, SCL). LCD pin 2 (VDD) is cut from the backpack VCC
(hand modification) and fed 5 V by its own wire. Verified on the bench by Joshua 2026-12-01.
"""
import schemdraw.elements as elm


def draw_lcd(d, x, y, vcc_net, v5_net, notes=''):
    """Draw backpack + LCD with the backpack's top pin (GND) at (x, y). Returns the lowest y used."""
    bp = elm.Ic(pins=[elm.IcPin(name='GND', anchorname='gnd', side='left', slot='4/4'),
                      elm.IcPin(name='VCC', anchorname='vcc', side='left', slot='3/4'),
                      elm.IcPin(name='SDA', anchorname='sda', side='left', slot='2/4'),
                      elm.IcPin(name='SCL', anchorname='scl', side='left', slot='1/4')],
                size=(3.0, 4), pinspacing=1.0).theta(0).at((x, y)).anchor('gnd')
    d += bp
    bot = y - 3.5
    d.add(elm.Label().at((x + 2.0, y + 0.8)).label('Interfaz I2C\nPCF8574T', loc='top', fontsize=10))
    # backpack pins
    d.add(elm.Line().at(bp.gnd).left(0.5)); d.add(elm.Ground())
    for a, t in [('vcc', vcc_net), ('sda', 'SDA'), ('scl', 'SCL')]:
        d.add(elm.Line().at(getattr(bp, a)).left(1.6)); d.add(elm.Dot(open=True)); d.add(elm.Label().label(t, loc='left'))
    # LCD block, soldered on the backpack's 16 pins (backpack box spans x+0.5..x+3.5, y+0.5..y-3.5)
    lx, lw = x + 5.0, 4.4
    for p0, p1 in [((lx, y + 0.5), (lx + lw, y + 0.5)), ((lx + lw, y + 0.5), (lx + lw, bot)),
                   ((lx + lw, bot), (lx, bot)), ((lx, bot), (lx, y + 0.5))]:
        d.add(elm.Line().at(p0).to(p1))
    d.add(elm.Label().at((lx + lw / 2, y - 0.9)).label('LCD 16x2\nRadox 870-408\n(HD44780)', fontsize=11))
    d.add(elm.Label().at((lx + lw / 2, bot + 0.35)).label('VDD (pin 2)', fontsize=10))
    d.add(elm.Line().at((x + 3.5, y - 1.5)).to((lx, y - 1.5)))
    d.add(elm.Label().at((x + 4.25, y - 1.5)).label('16 pines\nsoldados', loc='top', fontsize=8))
    vdd = (lx + lw / 2, bot)
    # separate 5 V wire to LCD pin 2
    wy = bot - 1.2
    d.add(elm.Line().at(vdd).to((vdd[0], wy)))
    d.add(elm.Line().to((x - 1.6, wy))); d.add(elm.Dot(open=True)); d.add(elm.Label().label(v5_net, loc='left'))
    d.add(elm.Label().at(((x - 1.6 + vdd[0]) / 2, wy - 0.05)).label(
        'VDD pin 2 = 5 V (cortado de VCC de la interfaz)', loc='bottom', fontsize=9))
    d.add(elm.Label().at((x - 1.6, wy - 1.0)).label(
        'Potenciómetro de contraste y jumper de luz de fondo en la interfaz. GND común.\n'
        'Alimentación verificada en banco 2026-12-01: caracteres visibles, SDA/SCL en reposo ≈3.3 V.'
        + (('\n' + notes) if notes else ''), loc='right', halign='left', fontsize=9))
    return wy - 2.2
