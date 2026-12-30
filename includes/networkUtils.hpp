/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   networkUtils.hpp                                   :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: mvidal-h <mvidal-h@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/30 00:00:00 by mvidal-h          #+#    #+#             */
/*   Updated: 2026/12/30 00:00:00 by mvidal-h         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#ifndef NETWORKUTILS_HPP
#define NETWORKUTILS_HPP

#include <string>
#include <netinet/in.h> // struct in_addr

/**
 * Utilidades de red hechas solo con funciones permitidas por el subject.
 */
namespace networkUtils
{
	std::string ipToString(const struct in_addr &addr);
}

#endif
