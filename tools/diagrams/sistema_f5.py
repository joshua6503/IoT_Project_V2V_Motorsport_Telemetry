import matplotlib; matplotlib.use('Agg')
import matplotlib.pyplot as plt
from matplotlib.patches import FancyBboxPatch
fig, ax = plt.subplots(figsize=(16, 9.6)); ax.set_xlim(0,16); ax.set_ylim(0,9.6); ax.axis('off')
def box(x,y,w,h,title,body,fc='white',ls='-',tsize=13,bsize=10):
    ax.add_patch(FancyBboxPatch((x,y),w,h,boxstyle='round,pad=0.08',fc=fc,ec='black',lw=1.5,ls=ls))
    ax.text(x+w/2,y+h-0.3,title,ha='center',va='top',fontsize=tsize,weight='bold')
    ax.text(x+w/2,y+h-0.8,body,ha='center',va='top',fontsize=bsize,linespacing=1.4)
def arrow(x1,y1,x2,y2,txt='',ls='-',off=(0,0.18),va='bottom',fs=9,color='black'):
    ax.annotate('',xy=(x2,y2),xytext=(x1,y1),arrowprops=dict(arrowstyle='<|-|>',lw=1.6,ls=ls,color=color))
    if txt: ax.text((x1+x2)/2+off[0],(y1+y2)/2+off[1],txt,ha='center',va=va,fontsize=fs,color=color)
ax.text(8,9.3,'V2V Motorsport Telemetry — arquitectura F5 (sistema IoT)',ha='center',fontsize=16,weight='bold')
SPEED = 'TPS + freno → modelo de velocidad\n(firmware/common) → speed_kmh, odo_m'
def node(y,title,body):
    box(0.3,y,4.4,3.5,title,body)
    ax.add_patch(FancyBboxPatch((0.6,y+0.2),3.8,0.8,boxstyle='round,pad=0.05',fc='#e8f0fe',ec='black',lw=1))
    ax.text(2.5,y+0.6,SPEED,ha='center',va='center',fontsize=9)
node(5.5,'Nodo A · FRDM-RW612','rw612-a · FreeRTOS + lwIP\nHC-SR04 · DHT11 · pot freno · pot TPS\nLCD 16x2 + PCF8574T (I2C FC2)\nLEDs + buzzer activo · alert_evaluate()')
node(0.9,'Nodo B · ESP32 DevKit','esp32-b · Arduino\nHC-SR04 · DHT11 · pot freno · pot TPS\nLCD 16x2 + PCF8574T (I2C GPIO21/22)\nLEDs + buzzer pasivo · alert_evaluate()')
box(7.3,2.9,3.7,4.4,'Raspberry Pi 5 · modo pit',
    'AP Wi-Fi «V2V-PIT»\n2.4 GHz · WPA2 · DHCP\nred 10.42.0.0/24\n\nBroker Mosquitto\n10.42.0.1:1883\nusuarios con contraseña\nACL: cada nodo solo publica\nsus tópicos y lee sus comandos')
box(12.2,2.6,3.6,5.0,'Laptop · dashboard Python',
    'Tkinter + paho-mqtt\n\nvista de pista:\nodo_m → posición de cada nodo\nvelocidad y TPS por nodo\nregistro de alertas\n\ncomandos alert / clear\n(v2v/{nodo}/cmd, v2v/all/cmd)\nreenvío de frenado brusco')
MQTT = 'MQTT por Wi-Fi\npub: telemetry (speed_kmh,\nodo_m, tps_pct), sensor/*,\nalert, status · sub: cmd'
arrow(4.8,6.2,7.2,6.2,MQTT,off=(0,0.12),fs=8.5)
arrow(4.8,3.4,7.2,3.4,MQTT,off=(0,-0.12),va='top',fs=8.5)
arrow(11.1,5.1,12.1,5.1,'sub v2v/#\npub\nv2v/+/cmd',off=(0,0.12),fs=8)
arrow(2.5,5.4,2.5,4.5,'',ls='--',color='#1a56db')
ax.text(2.75,4.95,'BLE V2V por advertising (ADR-0006)\nnodo a nodo, sin conexión GATT\nen implementación',
        ha='left',va='center',fontsize=9,color='#1a56db',weight='bold')
ax.text(8,0.3,'Cada nodo calcula su velocidad, decide y actúa localmente (LEDs, buzzer, LCD); por MQTT publica sus variables y recibe comandos del dashboard.\n'
        'El enlace BLE V2V (eventos críticos directos entre nodos) está en implementación (F5); Wi-Fi y BLE a la vez en la RW612 (D5).',
        ha='center',fontsize=10,style='italic')
fig.savefig('sistema_f5.png',dpi=150,bbox_inches='tight',facecolor='white'); fig.savefig('sistema_f5.svg',bbox_inches='tight',facecolor='white')
