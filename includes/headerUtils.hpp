/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   headerUtils.hpp                                    :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: mvidal-h <mvidal-h@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/28 00:00:00 by mvidal-h          #+#    #+#             */
/*   Updated: 2026/12/28 00:00:00 by mvidal-h         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#ifndef HEADERUTILS_HPP
#define HEADERUTILS_HPP

#include <string>

/**
 * Reglas de sintaxis de las cabeceras HTTP, compartidas por el parser de
 * peticiones (HTTPRequestParser) y por la salida del CGI (CgiHandler).
 * No lanzan excepciones: cada llamador decide su error (400 si falla el
 * cliente, 502 si falla el script CGI).
 */
namespace headerUtils
{
	bool isValidHeaderName(const std::string &name);
	bool isValidHeaderValue(const std::string &value);
	bool parseHeaderLine(const std::string &headerLine, std::string &key, std::string &value);
}

#endif
