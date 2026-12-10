#include "ns3/log.h"
#include "observador.h"

#include <algorithm>
#include <cmath>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("Observador");

Observador::Observador (Time inicio, Time fin)
  : m_inicio (inicio), m_fin (fin), m_enviados (0), m_recibidos (0), m_octetos (0)
{
}

bool
Observador::EnVentana (Time instante)
{
  return instante >= m_inicio && instante <= m_fin;
}

void
Observador::VigilarFuente (Ptr<Application> fuente)
{
  fuente->TraceConnectWithoutContext ("Tx",
                                      MakeCallback (&Observador::PaqueteEnviado, this));
}

void
Observador::VigilarSumidero (Ptr<Application> sumidero)
{
  sumidero->TraceConnectWithoutContext ("RxWithSeqTsSize",
                                        MakeCallback (&Observador::PaqueteRecibido, this));
}

void
Observador::VigilarSumideroTcp (Ptr<Application> sumidero)
{
  sumidero->TraceConnectWithoutContext ("Rx",
                                        MakeCallback (&Observador::OctetosRecibidos, this));
}

void
Observador::PaqueteEnviado (Ptr<const Packet> /*paquete*/)
{
  if (EnVentana (Simulator::Now ()))
    {
      m_enviados++;
    }
}

void
Observador::PaqueteRecibido (Ptr<const Packet> /*paquete*/, const Address &origen,
                             const Address &/*destino*/, const SeqTsSizeHeader &cabecera)
{
  // Se clasifica por instante de envío, igual que en PaqueteEnviado
  if (!EnVentana (cabecera.GetTs ()))
    {
      return;
    }
  m_recibidos++;
  Time retardo = Simulator::Now () - cabecera.GetTs ();
  m_retardo.Update (retardo.GetSeconds () * 1000);
  m_retardos.push_back (retardo.GetSeconds () * 1000);

  if (m_ultimoRetardo.count (origen) > 0)
    {
      Time diferencia = retardo - m_ultimoRetardo[origen];
      m_jitter.Update (std::abs (diferencia.GetSeconds ()) * 1000);
    }
  m_ultimoRetardo[origen] = retardo;
}

void
Observador::OctetosRecibidos (Ptr<const Packet> paquete, const Address &/*origen*/)
{
  if (EnVentana (Simulator::Now ()))
    {
      m_octetos += paquete->GetSize ();
    }
}

double
Observador::RetardoMedio ()
{
  return m_retardos.empty () ? 0 : m_retardo.Avg ();
}

// Retardo máximo del 95 % de los paquetes: se ordenan los retardos de menor
// a mayor y se toma el que ocupa la posición del 95 % de la lista
double
Observador::Retardo95 ()
{
  if (m_retardos.empty ())
    {
      return 0;
    }
  std::vector<double> ordenados (m_retardos);
  std::sort (ordenados.begin (), ordenados.end ());
  return ordenados[(size_t) (0.95 * (ordenados.size () - 1))];
}

double
Observador::JitterMedio ()
{
  return m_jitter.Count () > 0 ? m_jitter.Avg () : 0;
}

double
Observador::Perdidas ()
{
  if (m_enviados == 0)
    {
      return 0;
    }
  return 100.0 * (double) (m_enviados - std::min (m_enviados, m_recibidos)) / m_enviados;
}

double
Observador::Goodput ()
{
  return m_octetos * 8.0 / (m_fin - m_inicio).GetSeconds () / 1e6;
}
