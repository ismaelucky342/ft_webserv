/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   headerUtils.cpp                                    :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: mvidal-h <mvidal-h@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/28 00:00:00 by mvidal-h          #+#    #+#             */
/*   Updated: 2026/12/28 00:00:00 by mvidal-h         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "headerUtils.hpp"
#include "stringUtils.hpp"

/**
 * Checks if a header name is valid, according to the token HTTP specification.
 * It allows alphanumeric characters and the following special characters: !#$%&'*+-.^_`|~
 *
 * name: The header name to check.
 * @return true if the header name is valid, false otherwise.
 */
bool headerUtils::isValidHeaderName(const std::string &name)
{
	if (name.empty())
		return false;

	std::string validChars = "!#$%&'*+-.^_`|~";
	for (size_t i = 0; i < name.size(); ++i)
	{
		unsigned char c = static_cast<unsigned char>(name[i]); // Convertimos a unsigned char para evitar problemas con caracteres extendidos y comparaciones negativas.
		// Si no esta entre A-Z, a-z, 0-9 o no esta en los caracteres especiales permitidos, devolvemos false.
		if (!((c >= 'A' && c <= 'Z') ||
			  (c >= 'a' && c <= 'z') ||
			  (c >= '0' && c <= '9') ||
			  validChars.find(c) != std::string::npos))
			return false;
	}
	return true;
}

/**
 * Checks if a header value is valid.
 * It rejects control characters (ASCII 0-31), except tab (ASCII 9), and DEL (ASCII 127).
 *
 * value: The header value to check.
 * @return true if the header value is valid, false otherwise.
 */
bool headerUtils::isValidHeaderValue(const std::string &value)
{
	for (size_t i = 0; i < value.size(); ++i)
	{
		unsigned char c = static_cast<unsigned char>(value[i]); // Como convertimos el valor a unsigned char, no nos encotraremos valores negativos por lo que no validamos que c >= 0.
		if ((c <= 31 && c != 9) || c == 127) // ASCII 127 es DEL, que también es un carácter de control. c != 9 permite el tab o '\t' (ASCII 9).
			return false;
	}
	return true;
}

/**
 * Parses a single header line ("Name: value"), already without the final CRLF.
 * It rejects obsolete line folding (lines starting with a space or tab, RFC 7230),
 * lines without ':', invalid names and values with control characters.
 * The value is validated before trimming the spaces and tabs around it, which
 * RFC 7230 says must be ignored.
 *
 * headerLine: The header line to parse.
 * key: The key of the header (as received, not lowercased).
 * value: The value of the header, trimmed.
 * @return true if the line is a valid header, false otherwise.
 */
bool headerUtils::parseHeaderLine(const std::string &headerLine, std::string &key, std::string &value)
{
	// Obsolete line folding (obs-fold): un header partido en varias lineas, donde las siguientes empiezan por espacio o tabulador. Es obsoleto segun la RFC 7230 y no lo soportamos.
	if (!headerLine.empty() && (headerLine[0] == ' ' || headerLine[0] == '\t'))
		return false;

	size_t colonPos = headerLine.find(':');
	if (colonPos == std::string::npos)
		return false;

	key = headerLine.substr(0, colonPos);
	if (!isValidHeaderName(key))
		return false;

	value = headerLine.substr(colonPos + 1);
	if (!isValidHeaderValue(value))
		return false;

	value = stringUtils::trim(value);
	return true;
}
