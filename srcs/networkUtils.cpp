/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   networkUtils.cpp                                   :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: mvidal-h <mvidal-h@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/30 00:00:00 by mvidal-h          #+#    #+#             */
/*   Updated: 2026/12/30 00:00:00 by mvidal-h         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include <sstream> // std::ostringstream
#include "networkUtils.hpp"

/**
 * Convierte una direccion IPv4 binaria a texto ("192.168.1.42").
 * Sustituye a inet_ntoa(), que no esta entre las funciones permitidas.
 *
 * Ejemplo: 192.168.1.42 es 0xC0A8012A (C0 = 192, A8 = 168, 01 = 1, 2A = 42).
 * Con >> llevamos cada octeto al final del numero y con & 0xFF descartamos el resto.
 *
 * @param addr La direccion IPv4, en orden de bytes de red.
 * @return La IP en texto.
 */
std::string networkUtils::ipToString(const struct in_addr &addr)
{
	unsigned long ip = ntohl(addr.s_addr); // De orden de bytes de red a orden de bytes del host.
	std::ostringstream oss;

	oss << ((ip >> 24) & 0xFF) << '.' << ((ip >> 16) & 0xFF) << '.'
		<< ((ip >> 8) & 0xFF) << '.' << (ip & 0xFF);
	return oss.str();
}
