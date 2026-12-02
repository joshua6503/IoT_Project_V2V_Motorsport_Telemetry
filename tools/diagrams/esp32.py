import schemdraw, schemdraw.elements as elm
schemdraw.config(fontsize=11, lw=1.3)
d = schemdraw.Drawing(show=False)
ic = elm.Ic(pins=[
    elm.IcPin(name='3V3', side='right', slot='14/14'),
    elm.IcPin(name='GPIO32 (ADC1_CH4)', side='right', slot='13/14'),
    elm.IcPin(name='GPIO34 (ADC1_CH6)', side='right', slot='12/14'),
    elm.IcPin(name='GPIO4', side='right', slot='11/14'),
    elm.IcPin(name='GPIO18', side='right', slot='10/14'),
    elm.IcPin(name='GPIO19', side='right', slot='9/14'),
    elm.IcPin(name='GPIO21', side='right', slot='8/14'),
    elm.IcPin(name='GPIO22', side='right', slot='7/14'),
    elm.IcPin(name='GPIO25', side='right', slot='6/14'),
    elm.IcPin(name='GPIO26', side='right', slot='5/14'),
    elm.IcPin(name='GPIO27', side='right', slot='4/14'),
    elm.IcPin(name='GPIO33', side='right', slot='3/14'),
    elm.IcPin(name='VIN (5 V)', side='right', slot='2/14'),
    elm.IcPin(name='GND', side='right', slot='1/14'),
], size=(6.5, 19), pinspacing=1.3, edgepadH=0.6, label='', lblsize=12)
d += ic
d.add(elm.Label().at((ic['GND'][0]-6.2, (ic['3V3'][1]+ic['GND'][1])/2)).label('ESP32\nDevKit\n\nesp32-b\n\nUSB → laptop\n(COM3)\n\nBOOT =\nGPIO0\n(en la placa)', halign='left', fontsize=11))
def net(pin, text):
    d.add(elm.Line().at(getattr(ic, pin)).right(1.2)); d.add(elm.Dot(open=True))
    d.add(elm.Label().label(text, loc='right', ofst=0.1))
net('3V3','3V3'); net('GPIO32 (ADC1_CH4)','FRENO'); net('GPIO33','BUZZ'); net('VIN (5 V)','5V')
net('GPIO34 (ADC1_CH6)','TPS'); net('GPIO4','DHT'); net('GPIO18','TRIG'); net('GPIO19','ECHO')
net('GPIO21','SDA'); net('GPIO22','SCL')
d.add(elm.Line().at(ic.GND).right(1.2)); d.add(elm.Ground())
for pin, col in [('GPIO25','verde'),('GPIO26','amarillo'),('GPIO27','rojo')]:
    d.add(elm.Line().at(getattr(ic, pin)).right(1.2))
    d.add(elm.Resistor().right().label('220 Ω'))
    d.add(elm.LED().right().label(f'LED {col}', loc='bottom', ofst=(-1.4,0)))
    d.add(elm.Line().right(0.4)); d.add(elm.Ground())
# Buzzer column
bx = ic['3V3'][0] + 14; top = ic['3V3'][1] + 0.8
d.add(elm.Dot(open=True).at((bx, top))); d.add(elm.Label().at((bx, top)).label('5V', loc='top'))
d.add(elm.Line().at((bx, top)).down(0.6))
A = d.here
sp = d.add(elm.RBox().down().length(2.2))
B = d.here
d.add(elm.Line().down(0.6))
q = d.add(elm.BjtNpn(circle=True).theta(0).anchor('collector'))
# flyback diode in parallel with buzzer (cathode to 5V)
d.add(elm.Line().at(A).left(1.4)); d.add(elm.Dot().at(A))
d.add(elm.Line().at(B).left(1.4)); d.add(elm.Dot().at(B))
d.add(elm.Diode().at((A[0]-1.4, B[1])).to((A[0]-1.4, A[1])))
d.add(elm.Label().at((A[0]-1.7, (A[1]+B[1])/2)).label('Diodo 1N4148\n(banda a 5V)\nopcional', halign='right', fontsize=9))
d.add(elm.Label().at((bx+1.4, top-1.9)).label('Buzzer pasivo\n(PWM 2.5 kHz)\n+ arriba (5V)\n− al colector', halign='left'))
d.add(elm.Label().at((bx+1.4, top-5.0)).label('NPN 2N2222A\ncara plana al frente:\nE · B · C', halign='left'))
d.add(elm.Line().at(q.emitter).down(0.5)); d.add(elm.Ground())
d.add(elm.Resistor().at(q.base).left().label('1 kΩ'))
d.add(elm.Dot(open=True)); d.add(elm.Label().label('BUZZ', loc='left', ofst=0.1))
# Pot column
px = bx + 10
d.add(elm.Dot(open=True).at((px, top))); d.add(elm.Label().label('3V3', loc='top'))
d.add(elm.Resistor().down().label('5.6 kΩ', loc='bottom'))
pot = d.add(elm.Potentiometer().down())
d.add(elm.Label().at((px-1.0, (pot.start[1]+pot.end[1])/2)).label('Pot 50 kΩ\n(freno)', halign='right'))
d.add(elm.Resistor().down().label('2.7 kΩ', loc='bottom'))
d.add(elm.Ground())
d.add(elm.Line().at(pot.tap).right(1.0)); d.add(elm.Dot(open=True))
d.add(elm.Label().label('FRENO', loc='right', ofst=0.1))
# TPS pot (proposed)
px2 = bx + 20
d.add(elm.Dot(open=True).at((px2, top))); d.add(elm.Label().label('3V3', loc='top'))
d.add(elm.Resistor().down().label('5.6 kΩ', loc='bottom'))
pot2 = d.add(elm.Potentiometer().down())
d.add(elm.Label().at((px2-1.0, (pot2.start[1]+pot2.end[1])/2)).label('Pot 100 kΩ\n(TPS)', halign='right'))
d.add(elm.Resistor().down().label('2.7 kΩ', loc='bottom'))
d.add(elm.Ground())
d.add(elm.Line().at(pot2.tap).right(1.0)); d.add(elm.Dot(open=True))
d.add(elm.Label().label('TPS\n0.08–3.13 V', loc='right', ofst=0.1))
# HC-SR04 (proposed)
sx = bx + 2.5; hy = top - 11
hc = elm.Ic(pins=[elm.IcPin(name='VCC', anchorname='vcc', side='left', slot='4/4'),elm.IcPin(name='TRIG', anchorname='trig', side='left', slot='3/4'),
                  elm.IcPin(name='ECHO', anchorname='echo', side='left', slot='2/4'),elm.IcPin(name='GND', anchorname='gnd', side='left', slot='1/4')],
            size=(3.2,4), pinspacing=1.0).theta(0).at((sx, hy)).anchor('vcc')
d += hc
d.add(elm.Label().at((sx+1.6, hy+1.25)).label('HC-SR04 (ARD-350, 5 V)\npropuesto', fontsize=11))
d.add(elm.Line().at(hc.vcc).left(1)); d.add(elm.Dot(open=True)); d.add(elm.Label().label('5V', loc='left'))
d.add(elm.Line().at(hc.trig).left(1)); d.add(elm.Dot(open=True)); d.add(elm.Label().label('TRIG', loc='left'))
d.add(elm.Line().at(hc.gnd).left(0.5)); d.add(elm.Ground())
d.add(elm.Line().at(hc.echo).left(1.0))
d.add(elm.Resistor().left().label('2 kΩ')); d.add(elm.Dot()); M = d.here
d.add(elm.Line().left(0.8)); d.add(elm.Dot(open=True)); d.add(elm.Label().label('ECHO (≈2.9 V)', loc='left'))
d.add(elm.Resistor().at(M).down().label('2.7 kΩ', loc='bottom')); d.add(elm.Ground())
# DHT11 (proposed)
dy = hy - 6.5
dh = elm.Ic(pins=[elm.IcPin(name='VCC', anchorname='vcc', side='left', slot='3/3'),elm.IcPin(name='DATA', anchorname='data', side='left', slot='2/3'),
                  elm.IcPin(name='GND', anchorname='gnd', side='left', slot='1/3')], size=(3.2,3), pinspacing=1.0).theta(0).at((sx, dy)).anchor('vcc')
d += dh
d.add(elm.Label().at((sx+1.6, dy+1.25)).label('DHT11 (ARD-360, módulo, 3.3 V)\npropuesto', fontsize=11))
for a,t in [('vcc','3V3'),('data','DHT')]:
    d.add(elm.Line().at(getattr(dh,a)).left(1)); d.add(elm.Dot(open=True)); d.add(elm.Label().label(t, loc='left'))
d.add(elm.Line().at(dh.gnd).left(0.5)); d.add(elm.Ground())
d.add(elm.Label().at((sx+5.2, dy-1)).label('Sensor sin módulo:\npull-up 10 kΩ\nDATA → 3V3', halign='left', fontsize=9))
# LCD 16x2 + PCF8574T backpack (decision D4, same display as node A): dashed, pending bench check
oy = dy - 6.5
ol = elm.Ic(pins=[elm.IcPin(name='VCC', anchorname='vcc', side='left', slot='5/5'),elm.IcPin(name='GND', anchorname='gnd', side='left', slot='4/5'),
                  elm.IcPin(name='SCL', anchorname='scl', side='left', slot='3/5'),elm.IcPin(name='SDA', anchorname='sda', side='left', slot='2/5'),
                  elm.IcPin(name='VDD (pin 2)', anchorname='vdd', side='left', slot='1/5')],
            size=(3.6,5), pinspacing=1.0).theta(0).at((sx, oy)).anchor('vcc').linestyle('--')
d += ol
d.add(elm.Label().at((sx+1.8, oy+1.6)).label('LCD 16x2 Radox 870-408 + PCF8574T\npendiente de verificar en banco', fontsize=11))
d.add(elm.Line().at(ol.vcc).left(1).linestyle('--')); d.add(elm.Dot(open=True)); d.add(elm.Label().label('3V3 (VCC mochila)', loc='left'))
d.add(elm.Line().at(ol.gnd).left(0.5).linestyle('--')); d.add(elm.Ground())
for a,t in [('scl','SCL'),('sda','SDA')]:
    d.add(elm.Line().at(getattr(ol,a)).left(1).linestyle('--')); d.add(elm.Dot(open=True)); d.add(elm.Label().label(t, loc='left'))
d.add(elm.Line().at(ol.vdd).left(1).linestyle('--')); d.add(elm.Dot(open=True)); d.add(elm.Label().label('5V (VIN)', loc='left'))
d.add(elm.Label().at((sx+5.4, oy-0.6)).label('VDD del LCD cortado de la\nVCC de la mochila (a mano):\nmochila 3.3 V, VDD 5 V', halign='left', fontsize=9))
d.add(elm.Label().at((ic['GND'][0]-4.5, ic['GND'][1]-2.4)).label(
 'Mismo nombre = mismo punto (3V3, 5V, FRENO, TPS, BUZZ, TRIG, ECHO, DHT, SDA, SCL). Todas las tierras van al GND del ESP32.\n'
 'Ultrasónico, DHT11, pot TPS y LCD: pines propuestos, pendientes de verificar en banco.\n'
 'LED: pata larga (ánodo) hacia la resistencia, pata corta a GND.   Rango del cursor del freno ≈ 0.15–2.98 V (calculado, no medido).\n'
 'Diodo opcional en paralelo con el buzzer (protege al transistor). Buzzer pasivo: suena solo con PWM.', loc='right', halign='left'))
d.save('esp32_conexiones.svg'); d.save('esp32_conexiones.png', dpi=170)
