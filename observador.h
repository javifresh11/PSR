#ifndef OBSERVADOR_H
#define OBSERVADOR_H

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/applications-module.h"
#include "ns3/stats-module.h"

#include <map>
#include <vector>

using namespace ns3;

// ======================================================================
// Observador: recoge las métricas de una clase de tráfico a partir de las
// trazas de las aplicaciones.
//
//  - Fuentes UDP (OnOff, traza "Tx"): cuenta los paquetes enviados.
//  - Sumideros UDP (PacketSink, traza "RxWithSeqTsSize"): cada paquete lleva
//    una cabecera SeqTsSize con su instante de envío, de la que se obtiene el
//    retardo extremo a extremo y, por flujo, la variación de retardo (jitter).
//  - Sumideros TCP (PacketSink, traza "Rx"): cuenta los octetos recibidos
//    para calcular el goodput.
//
// Solo se contabiliza lo enviado y recibido dentro de la ventana de medida
// [inicio, fin], para descartar el periodo transitorio.
// ======================================================================
class Observador
{
public:
           Observador          (Time inicio, Time fin);
  void     VigilarFuente       (Ptr<Application> fuente);
  void     VigilarSumidero     (Ptr<Application> sumidero);
  void     VigilarSumideroTcp  (Ptr<Application> sumidero);

  void     PaqueteEnviado      (Ptr<const Packet> paquete);
  void     PaqueteRecibido     (Ptr<const Packet> paquete, const Address &origen,
                                const Address &destino, const SeqTsSizeHeader &cabecera);
  void     OctetosRecibidos    (Ptr<const Packet> paquete, const Address &origen);

  double   RetardoMedio        ();   // ms
  double   Retardo95           ();   // ms: retardo máximo del 95 % de los paquetes
  double   JitterMedio         ();   // ms
  double   Perdidas            ();   // %
  double   Goodput             ();   // Mbps

private:
  bool     EnVentana           (Time instante);

  Time                    m_inicio;
  Time                    m_fin;
  uint64_t                m_enviados;
  uint64_t                m_recibidos;
  uint64_t                m_octetos;
  Average<double>         m_retardo;
  Average<double>         m_jitter;
  std::vector<double>     m_retardos;
  // Último retardo de cada flujo, para calcular el jitter. Un mismo
  // sumidero puede recibir varios flujos (el del servidor VoIP recibe las
  // 10 llamadas), así que se guarda uno por dirección de origen.
  std::map<Address, Time> m_ultimoRetardo;
};

#endif
