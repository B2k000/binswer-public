// SPDX-License-Identifier: MIT

namespace Binswer;

internal static class BrowserRules
{
    // Keep this small list aligned with the third-party rules in src/binswer.c.
    private static readonly string[] BlockedDomains =
    [
        "doubleclick.net", "googlesyndication.com", "googleadservices.com",
        "googletagservices.com", "google-analytics.com", "googletagmanager.com",
        "scorecardresearch.com", "adsrvr.org", "adnxs.com", "criteo.com",
        "criteo.net", "taboola.com", "outbrain.com"
    ];

    internal static bool IsWebUri(Uri? uri) =>
        uri is { IsAbsoluteUri: true } && uri.Host.Length > 0 &&
        (uri.Scheme == Uri.UriSchemeHttp || uri.Scheme == Uri.UriSchemeHttps);

    internal static Uri? FromInput(string input)
    {
        input = input.Trim();
        if (input.Length == 0 || input.StartsWith('/') || input.StartsWith('\\') ||
            (input.Length >= 2 && char.IsAsciiLetter(input[0]) && input[1] == ':'))
            return null;

        if (Uri.TryCreate(input, UriKind.Absolute, out var direct))
        {
            if (IsWebUri(direct))
                return direct;
            if (direct.Scheme is "file" or "javascript" or "data" or "mailto")
                return null;
        }
        if (input.Contains("://", StringComparison.Ordinal))
            return null;
        if (!input.Any(char.IsWhiteSpace) &&
            Uri.TryCreate("https://" + input, UriKind.Absolute, out var prefixed) &&
            IsWebUri(prefixed) && prefixed.UserInfo.Length == 0 &&
            (prefixed.Host.Contains('.') || prefixed.IsLoopback ||
             prefixed.HostNameType is UriHostNameType.IPv4 or UriHostNameType.IPv6 ||
             !prefixed.IsDefaultPort))
        {
            return prefixed.IsLoopback ? new Uri("http://" + input) : prefixed;
        }
        return new Uri("https://duckduckgo.com/?q=" + Uri.EscapeDataString(input));
    }

    internal static bool Blocks(Uri request, Uri document)
    {
        if (!IsWebUri(request) || !IsWebUri(document))
            return false;
        foreach (var domain in BlockedDomains)
        {
            if (Matches(request.IdnHost, domain))
                return !Matches(document.IdnHost, domain);
        }
        return false;
    }

    private static bool Matches(string host, string domain)
    {
        host = host.TrimEnd('.');
        return host.Equals(domain, StringComparison.OrdinalIgnoreCase) ||
               host.EndsWith("." + domain, StringComparison.OrdinalIgnoreCase);
    }
}
