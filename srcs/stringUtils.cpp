/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   stringUtils.cpp                                    :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: mvidal-h <mvidal-h@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/10/09 14:46:23 by mvidal-h          #+#    #+#             */
/*   Updated: 2026/12/11 12:51:23 by mvidal-h         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "stringUtils.hpp"
#include <cctype> // for std::tolower
#include <limits>

/**
 * Converts a character to lowercase.
 * 
 * c: The character to convert.
 * 
 * Returns the lowercase version of the character.
 */
char stringUtils::toLowerChar(char c)
{
	return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

/**
 * Converts a string to lowercase.
 * 
 * str: The string to convert.
 * 
 * Returns the lowercase version of the string.
 */
std::string stringUtils::toLowerString(const std::string &str)
{
	std::string lowerStr = str;
	std::transform(lowerStr.begin(), lowerStr.end(), lowerStr.begin(), stringUtils::toLowerChar);
	return lowerStr;
}

/**
 * Trims leading and trailing whitespace from a string.
 * 
 * str: The string to trim.
 * 
 * Returns the trimmed string.
 */
std::string stringUtils::trim(const std::string &str)
{
	size_t first = str.find_first_not_of(" \t\n\r\f\v");
	if (first == std::string::npos)
		return ""; // String is all whitespace

	size_t last = str.find_last_not_of(" \t\n\r\f\v");
	return str.substr(first, last - first + 1); // +1 porque substr toma la longitud, no el índice final
}

/**
 * Parses a string to a size_t value.
 * 
 * str: The string to parse.
 * result: Reference to store the parsed size_t value.
 * 
 * base: The base to use for parsing (default is 10).
 * Returns true if parsing was successful, false otherwise.
 */
bool stringUtils::parseSizeT(const std::string &str, size_t &result, const int &base)
{
	if (str.empty())
		return false;

	size_t value = 0;
	size_t digit = 0;
	size_t maxValue = std::numeric_limits<size_t>::max();

	if (base != 10 && base != 16)
		return false;
	for (size_t i = 0; i < str.size(); ++i)
	{
		if (base == 10 && !std::isdigit(static_cast<unsigned char>(str[i])))
			return false;
		else if (base == 16 && !std::isxdigit(static_cast<unsigned char>(str[i])))
			return false;
		if (std::isdigit(static_cast<unsigned char>(str[i])))
			digit = str[i] - '0';
		else
			digit = stringUtils::toLowerChar(static_cast<unsigned char>(str[i])) - 'a' + 10; // +10 porque 'a' representa 10 en hexadecimal
		if (value > (maxValue - digit) / base) // value × base + digit <= maxValue ---> despejando value:  value > (maxValue - digit) / base
			return false;

		value = value * base + digit;
	}
	result = value;
	return true;
}

/**
 * Parses a string to a long value.
 * 
 * str: The string to parse.
 * 
 * Returns the parsed long value.
 * Throws std::runtime_error if the string is not a valid number.
 */
long stringUtils::parseLong(const std::string &str)
{
	char *end;
	long value = std::strtol(
		str.c_str(), &end,
		10); // Convertimos el token actual a un número entero (long) usando strtol. end apunta al primer caracter que no se pudo convertir. (el 10 es la base a lo que lo queremos convertir)
	if (*end !=
		'\0') // Si end no apunta al final de la cadena, significa que hubo caracteres no numéricos en el token actual, por lo que lanzamos un error.
		throw std::runtime_error("Invalid number: " + str);
	return value;
}