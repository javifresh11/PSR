# PSR

ESTRUCTURA PEDIDA POR EL ENUNCIADO :
  fase3grupo01.zip
  ├── fase3grupo01.pdf      <- la memoria compilada en Overleaf
  └── fase3grupo01/         <- la carpeta de código de este zip, tal cual

memoria/
  memoria.tex                        -> sustituir el de Overleaf
  diagrama.png, modelo_ns3.png       -> subir a Overleaf 
  uml_clases.png, uml_secuencia.png, wireshark.png -> subir a Overleaf
 

fase3grupo01/   (10 ficheros)
  fase3grupo01.cc         programa principal (main)
  escenario.h/.cc         función Escenario: monta la red y simula
  conmutador.h/.cc        conmutador del profesor adaptado a full-dúplex
  observador.h/.cc        métricas de cada clase de tráfico
  validador.h/.cc         pruebas de verificación y validación
  punto.h                 clase Punto de la asignatura (intervalos de confianza)

EN NS-3:
  copiar la carpeta a ns-3/scratch/fase3grupo01/  (borrar scratch/proyecto
  antiguo o al menos su fase2grupo01.cc)

  Simulación (por defecto):
    NS_LOG="Fase3Grupo01=info" ./ns3 run "fase3grupo01"
    NS_LOG="Fase3Grupo01=info" ./ns3 run "fase3grupo01 --tipoCola=ns3::FqCoDelQueueDisc --buferMs=50"

  Verificación y validación (no simula el escenario):
    ./ns3 run "fase3grupo01 --validar=true"               (~13 min, 1 muestra)
    ./ns3 run "fase3grupo01 --validar=true --muestras=5"  (~70 min, con intervalos de confianza)

  Trazas PCAP (para Wireshark; ficheros fase3grupo01-n0/n1/n2-i1.pcap):
    ./ns3 run "fase3grupo01 --pcap=true --tSim=5s --tCalent=1s"
    (no se incluyen en la entrega: ocupan ~125 MB cada 5 s y se regeneran con esta orden)

  Ayuda con todos los parámetros:
    ./ns3 run "fase3grupo01 --help"

||| FASE DE VERIFICACION |||

1. PRUEBAS AISLADAS:

V1 – Comportamiento estadístico de la fuente de voz (PruebaFuenteVoz):
Qué comprueba: Que los generadores aleatorios de telefonía VoIP están bien configurados: emiten paquetes cada 20 ms exactos durante las ráfagas de habla, y alternan periodos de habla y silencio exponenciales con medias de 1,0 s y 1,35 s (actividad media del 42,5 %).
Para qué sirve: Garantiza que el tráfico de voz modelado en ns-3 coincide con el patrón real de una conversación telefónica (modelo Brady).

V2 – Tasa nominal de envío de vídeo (PruebaSinCongestion):Qué comprueba: Que sin congestión en la red, el receptor de vídeo recibe exactamente el número de paquetes por segundo que dicta la tasa binaria configurada (tasaVideo / tamañoPaquete).
Para qué sirve: Verifica que la aplicación generadora de vídeo no pierde ni retiene paquetes por errores de configuración de sockets o temporizadores.

V3 – Retardo físico mínimo y cero pérdidas sin congestión (PruebaSinCongestion):
Qué comprueba: Elimina las descargas TCP para dejar la red vacía y compara el retardo medido en la simulación con la fórmula matemática exacta: retardo de propagación troncal (30 ms) tiempos de transmisión en cada enlace (bits/capacidad) propagación de los cables locales (2 s), con 0% de pérdidas.
Para qué sirve: Demuestra que las capacidades (DataRate), retardos de canal (Delay) y tamaños de cabecera IP/UDP están bien definidos en toda la topología.

V7 – Funcionamiento full-duplex del conmutador (PruebaFullDuplex):
Qué comprueba: Pone a dos equipos conectados al conmutador a transmitirse 900 Mbps simultáneamente el uno al otro sobre enlaces de 1 Gbps, verificando que ambos reciben los 900 Mbps completos.
Para qué sirve: Confirma que el modelo de red local (Conmutador) opera realmente en modo full-duplex (capacidad bidireccional independiente sin colisiones ni reparto de medio compartido CSMA).

2. Pruebas sobre el escenario de referencia (PruebasReferencia, con cola FIFO):
Estas cuatro pruebas no requieren lanzar simulaciones extra: aprovechan la primera ejecución completa(con cola FIFO) para auditar el sistema bajo carga:

V4 – Dimensionamiento y límite temporal de la cola del router:
Qué comprueba: Que el tamaño máximo de la cola en paquetes (MaxSize) coincide con el tamaño calculado para el retardo de búfer deseado (buferMs), y que ningún paquete permanece esperando dentro de la cola (SojournTime) más tiempo que ese límite.
Para qué sirve: Verifica que el búfer del encaminador cuello de botella está bien dimensionado y no retiene paquetes indefinidamente.

V5 – Principio de conservación de paquetes UDP:
Qué comprueba: Que se cumple la identidad exacta:{Paquetes UDP enviados} = {Paquetes UDP recibidos} + {Paquetes UDP descartados}.
Para qué sirve: Asegura que no hay "fugas" silenciosas en el modelo (paquetes que desaparecen por tablas de enrutamiento mal configuradas, fallos de ARP o colas no monitorizadas).

V6 – Operación estricta en Capa 2 del conmutador:
Qué comprueba: Que el objeto Conmutador no tiene pila IPv4 instalada y tiene conectados exactamente todos los nodos previstos (puente interno, router y viviendas).
Para qué sirve: Garantiza que el conmutador actúa como un switch Ethernet transparente de nivel 2 y no como un router oculto.

V8 – Elasticidad y aprovechamiento del ancho de banda por TCP:
Qué comprueba: Que las descargas TCP ocupan el $100\%$ de la capacidad sobrante del enlace compartido que dejan libre la voz y el vídeo, descontando la sobrecarga de cabeceras TCP/IP 1460 / 1500.
Para qué sirve: Confirma que el control de congestión de TCP funciona correctamente y satura el cuello de botella en hora punta, reproduciendo el escenario realista de bufferbloat necesario para la validación posterior.
