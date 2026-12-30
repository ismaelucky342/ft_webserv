/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   cookieUtils.hpp                                    :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ide-dieg <ide-dieg@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/30 17:39:38 by ide-dieg          #+#    #+#             */
/*   Updated: 2026/12/30 17:39:44 by ide-dieg         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#ifndef COOKIE_UTILS_HPP
#define COOKIE_UTILS_HPP

#include <string>

namespace cookieUtils
{
	std::string sessionName(int port);
	std::string sessionId(const std::string &cookies, const std::string &name);
	std::string sessionHeader(const std::string &name, const std::string &id);
	std::string withoutReservedCookies(const std::string &cookies);
	bool setsReservedCookie(const std::string &header);
}

#endif
