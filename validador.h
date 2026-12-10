//
// Clase Validador: pruebas de verificación y validación del escenario.
//
// Se ejecuta solo cuando se lanza el programa con --validar=true; en ese
// caso no se hace la simulación normal. Cada prueba monta el escenario con
// unos parámetros concretos, conecta trazas de comprobación adicionales,
// compara lo obtenido con lo esperado e indica si la prueba se supera.
//
// Planificación y simulación de redes. Curso 2026-2027
//

#ifndef VALIDADOR_H
#define VALIDADOR_H

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/traffic-control-module.h"
#include "ns3/applications-module.h"
#include "ns3/stats-module.h"

#include "escenario.h"
#include "conmutador.h"

#include <map>
#include <vector>

using namespace ns3;

class Validador
{
public:
           Validador          (Parametros referencia, uint32_t muestras,
                               std::string disciplina, bool soloValidacion);
  // Ejecuta todas las pruebas y devuelve el número de pruebas no superadas
  uint32_t Ejecutar           ();

  // Llamado por Escenario antes de simular: conecta las trazas de
  // comprobación y reinicia los contadores
  void     PrepararTrazas     (const Parametros &par, Ptr<Conmutador> conmutador,
                               Ptr<QueueDisc> colaRouter);

private:
  // Pruebas de verificación
  void     PruebaFuenteVoz    ();
  void     PruebaSinCongestion ();
  void     PruebaFullDuplex   ();
  void     PruebasReferencia  (const Resultado &res);
  // Validación: escenario de referencia con las tres disciplinas
  void     Validacion         ();

  // Manejadores de trazas
  void     PaqueteEnviado     (std::string contexto, Ptr<const Packet> paquete);
  void     PaqueteRecibido    (Ptr<const Packet> paquete, const Address &origen,
                               const Address &destino, const SeqTsSizeHeader &cabecera);
  void     OctetosTcp         (Ptr<const Packet> paquete, const Address &origen);
  void     DescarteDispositivo (Ptr<const Packet> paquete);
  void     DescarteCola       (Ptr<const QueueDiscItem> item, const char *motivo);
  void     Permanencia        (Time tiempo);

  // Anota el resultado de una prueba
  void     Comprueba          (std::string prueba, std::string esperado,
                               std::string obtenido, bool superada);

  Parametros  m_referencia;     // escenario de referencia
  uint32_t    m_muestras;       // simulaciones por disciplina en la validación
  std::string m_disciplina;     // disciplina a validar ("todas" o una)
  bool        m_soloValidacion; // omite las pruebas de verificación
  uint32_t    m_fallos;

  // Datos de la simulación en curso
  Time        m_inicio;         // comienzo de la ventana de medida
  Time        m_fin;            // fin de la ventana de medida
  std::map<std::string, std::vector<double>> m_envioVoz;  // instantes por fuente
  uint64_t    m_enviadosUdp;
  uint64_t    m_recibidosUdp;
  uint64_t    m_descartesUdp;
  uint64_t    m_descartesTcp;
  uint64_t    m_paquetesVideo;  // recibidos en la ventana de medida
  uint64_t    m_paquetesVozBaj; // recibidos en la ventana de medida
  Average<double> m_permanencia;   // ms en la cola del router
  bool        m_conmutadorConIp;
  uint32_t    m_dispositivosConm;
  std::string m_tamColaRouter;
  // Evolución por tramos de 5 s (transitorio)
  std::map<int, Average<double>> m_retardoTramo;  // ms, voz de bajada
  std::map<int, uint64_t>        m_octetosTramo;  // descargas TCP
};

#endif // VALIDADOR_H
