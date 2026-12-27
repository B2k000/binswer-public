/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 binbesser2000 */
#include <errno.h>
#include <gtk/gtk.h>
#include <webkit/webkit.h>

#define APP_ID "de.binswer.Browser"
#define ASSETS "/de/binswer/Browser/"
#define IDLE_TIMEOUT (3 * G_TIME_SPAN_MINUTE)
#define CLOSED_LIMIT 12

#define BLOCKER_FILTER_ID "binswer-blocker"
#define BLOCK_THIRD_PARTY_HOST(host) \
    "{\"trigger\":{\"url-filter\":\"^https?://([a-z0-9_-]+[.])*" host "[.]?[:/]\"" \
    ",\"load-type\":[\"third-party\"]},\"action\":{\"type\":\"block\"}}"

static const char blocker_rules[] =
    "[" BLOCK_THIRD_PARTY_HOST("doubleclick[.]net")
    "," BLOCK_THIRD_PARTY_HOST("googlesyndication[.]com")
    "," BLOCK_THIRD_PARTY_HOST("googleadservices[.]com")
    "," BLOCK_THIRD_PARTY_HOST("googletagservices[.]com")
    "," BLOCK_THIRD_PARTY_HOST("google-analytics[.]com")
    "," BLOCK_THIRD_PARTY_HOST("googletagmanager[.]com")
    "," BLOCK_THIRD_PARTY_HOST("scorecardresearch[.]com")
    "," BLOCK_THIRD_PARTY_HOST("adsrvr[.]org")
    "," BLOCK_THIRD_PARTY_HOST("adnxs[.]com")
    "," BLOCK_THIRD_PARTY_HOST("criteo[.]com")
    "," BLOCK_THIRD_PARTY_HOST("criteo[.]net")
    "," BLOCK_THIRD_PARTY_HOST("taboola[.]com")
    "," BLOCK_THIRD_PARTY_HOST("outbrain[.]com") "]";

typedef struct Browser Browser;

typedef enum {
    LANGUAGE_ENGLISH,
    LANGUAGE_GERMAN
} Language;

typedef enum {
    STATUS_NONE,
    STATUS_LOAD_FAILED,
    STATUS_INVALID_CERTIFICATE,
    STATUS_PROCESS_ENDED,
    STATUS_DOWNLOAD_FAILED,
    STATUS_INVALID_ADDRESS,
    STATUS_PREFERENCES_FAILED
} Status;

typedef struct {
    Browser *browser;
    GtkWidget *token;
    GtkLabel *label;
    GtkButton *close;
    GtkWidget *audio;
    WebKitWebView *view;
    WebKitWebViewSessionState *history;
    GCancellable *permission;
    char *uri;
    char *title;
    Status status;
    char *status_detail;
    char *pending_uri;
    gboolean pending_reload;
    gint64 last_active;
} Tab;

typedef struct {
    char *uri;
    char *title;
    WebKitWebViewSessionState *history;
    int position;
} ClosedTab;

struct Browser {
    GtkWindow *window;
    GtkNotebook *tabs;
    GtkEntry *address;
    GtkEntry *search;
    GtkButton *back;
    GtkButton *forward;
    GtkButton *reload;
    GtkToggleButton *blocker;
    GtkButton *add;
    GtkDropDown *language_menu;
    Language language;
    GtkLabel *status;
    GtkStack *content;
    GtkWidget *home;
    Tab *active;
    GQueue closed;
    WebKitWebContext *context;
    WebKitNetworkSession *session;
    WebKitUserContentManager *content_manager;
    WebKitUserContentFilter *filter;
    gboolean filter_loading;
    gboolean filter_failed;
    gboolean closing;
    guint idle_timer;
};

static Tab *new_tab(Browser *browser, int position, ClosedTab *closed);
static void show_tab(Tab *tab, gboolean focus);
static void submit(Tab *tab, const char *input);
static void navigate_pending(Tab *tab);

static const char *localized(const Browser *browser, const char *english, const char *german)
{
    return browser->language == LANGUAGE_GERMAN ? german : english;
}

static char *preferences_path(void)
{
    return g_build_filename(g_get_user_config_dir(), "binswer", "preferences.ini", NULL);
}

static Language read_language(void)
{
    g_autofree char *path = preferences_path();
    g_autoptr(GKeyFile) preferences = g_key_file_new();
    if (g_key_file_load_from_file(preferences, path, G_KEY_FILE_NONE, NULL)) {
        g_autofree char *code = g_key_file_get_string(preferences, "Interface", "Language", NULL);
        if (g_strcmp0(code, "de") == 0)
            return LANGUAGE_GERMAN;
    }
    return LANGUAGE_ENGLISH;
}

static gboolean save_language(Language language, GError **error)
{
    g_autofree char *path = preferences_path();
    g_autofree char *directory = g_path_get_dirname(path);
    if (g_mkdir_with_parents(directory, 0700) == -1) {
        int failure = errno;
        g_set_error_literal(error, G_FILE_ERROR, g_file_error_from_errno(failure), g_strerror(failure));
        return FALSE;
    }

    g_autoptr(GKeyFile) preferences = g_key_file_new();
    g_key_file_load_from_file(preferences, path, G_KEY_FILE_NONE, NULL);
    g_key_file_set_string(preferences, "Interface", "Language", language == LANGUAGE_GERMAN ? "de" : "en");
    gsize length;
    g_autofree char *contents = g_key_file_to_data(preferences, &length, NULL);
    return g_file_set_contents_full(path, contents, length, G_FILE_SET_CONTENTS_CONSISTENT, 0600, error);
}

static void set_hint(GtkWidget *widget, const char *text)
{
    gtk_widget_set_tooltip_text(widget, text);
    gtk_accessible_update_property(GTK_ACCESSIBLE(widget), GTK_ACCESSIBLE_PROPERTY_LABEL, text, -1);
}

static void clear_permission(Tab *tab)
{
    if (tab->permission)
        g_cancellable_cancel(tab->permission);
    g_clear_object(&tab->permission);
}

static void closed_tab_free(gpointer data)
{
    ClosedTab *closed = data;
    g_clear_pointer(&closed->history, webkit_web_view_session_state_unref);
    g_free(closed->uri);
    g_free(closed->title);
    g_free(closed);
}

static void tab_free(gpointer data)
{
    Tab *tab = data;
    clear_permission(tab);
    g_clear_pointer(&tab->history, webkit_web_view_session_state_unref);
    g_free(tab->uri);
    g_free(tab->title);
    g_free(tab->status_detail);
    g_free(tab->pending_uri);
    g_free(tab);
}

static void browser_free(gpointer data)
{
    Browser *browser = data;
    if (browser->idle_timer)
        g_source_remove(browser->idle_timer);
    g_queue_clear_full(&browser->closed, closed_tab_free);
    g_clear_pointer(&browser->filter, webkit_user_content_filter_unref);
    g_clear_object(&browser->content_manager);
    g_clear_object(&browser->session);
    g_clear_object(&browser->context);
    g_free(browser);
}

static Tab *tab_at(Browser *browser, int index)
{
    GtkWidget *token = gtk_notebook_get_nth_page(browser->tabs, index);
    return token ? g_object_get_data(G_OBJECT(token), "tab") : NULL;
}

static void update_controls(Browser *browser)
{
    WebKitWebView *view = browser->active ? browser->active->view : NULL;
    gboolean loading = view && webkit_web_view_is_loading(view);
    gtk_widget_set_sensitive(GTK_WIDGET(browser->back), view && webkit_web_view_can_go_back(view));
    gtk_widget_set_sensitive(GTK_WIDGET(browser->forward), view && webkit_web_view_can_go_forward(view));
    gtk_widget_set_sensitive(GTK_WIDGET(browser->reload), view != NULL);
    gtk_button_set_icon_name(browser->reload, loading ? "process-stop-symbolic" : "view-refresh-symbolic");
    const char *hint = loading ? localized(browser, "Stop loading (Esc)", "Laden abbrechen (Esc)") :
        localized(browser, "Reload (Ctrl+R)", "Neu laden (Strg+R)");
    set_hint(GTK_WIDGET(browser->reload), hint);
    gtk_entry_set_progress_fraction(browser->address,
                                    loading ? webkit_web_view_get_estimated_load_progress(view) : 0);
}

static const char *status_message(Browser *browser, Status status)
{
    switch (status) {
    case STATUS_LOAD_FAILED:
        return localized(browser, "Could not load the page.", "Seite konnte nicht geladen werden.");
    case STATUS_INVALID_CERTIFICATE:
        return localized(browser, "The website's certificate is invalid.",
                         "Das Zertifikat der Website ist ungültig.");
    case STATUS_PROCESS_ENDED:
        return localized(browser, "The page process stopped. Reload the page.",
                         "Der Seitenprozess wurde beendet. Lade die Seite erneut.");
    case STATUS_DOWNLOAD_FAILED:
        return localized(browser, "The download failed.", "Download fehlgeschlagen.");
    case STATUS_INVALID_ADDRESS:
        return localized(browser, "Enter an HTTP or HTTPS address.", "Gib eine HTTP- oder HTTPS-Adresse ein.");
    case STATUS_PREFERENCES_FAILED:
        return localized(browser, "Could not save your language preference.",
                         "Die Spracheinstellung konnte nicht gespeichert werden.");
    case STATUS_NONE:
        return "";
    }
    return "";
}

static void show_status(Browser *browser)
{
    Tab *tab = browser->active;
    gboolean visible = tab && tab->status != STATUS_NONE;
    const char *message = visible ? status_message(browser, tab->status) : "";
    g_autofree char *text = visible && tab->status_detail
        ? g_strconcat(message, " ", tab->status_detail, NULL) : NULL;
    gtk_label_set_text(browser->status, text ? text : message);
    gtk_widget_set_visible(GTK_WIDGET(browser->status), visible);
}

static void set_status(Tab *tab, Status status, const char *detail)
{
    tab->status = status;
    g_free(tab->status_detail);
    tab->status_detail = g_strdup(detail);
    if (tab->browser->active == tab)
        show_status(tab->browser);
}

static void update_title(Tab *tab)
{
    const char *title = tab->title ? tab->title : tab->uri ? tab->uri : localized(tab->browser, "New tab", "Neuer Tab");
    gtk_label_set_text(tab->label, title);
    gtk_widget_set_tooltip_text(GTK_WIDGET(tab->label), title);
    if (tab->browser->active == tab) {
        g_autofree char *caption = tab->uri ? g_strdup_printf("%s — binswer", title) : g_strdup("binswer");
        gtk_window_set_title(tab->browser->window, caption);
    }
}

static void update_address(Tab *tab)
{
    if (tab->browser->active == tab)
        gtk_editable_set_text(GTK_EDITABLE(tab->browser->address), tab->uri ? tab->uri : "");
}

static void page_changed(WebKitWebView *view, WebKitLoadEvent event, Tab *tab)
{
    if (event == WEBKIT_LOAD_STARTED) {
        clear_permission(tab);
        set_status(tab, STATUS_NONE, NULL);
    }
    if (event == WEBKIT_LOAD_COMMITTED || event == WEBKIT_LOAD_REDIRECTED) {
        g_free(tab->uri);
        tab->uri = g_strdup(webkit_web_view_get_uri(view));
        update_address(tab);
        update_title(tab);
    }
    if (tab->browser->active == tab)
        update_controls(tab->browser);
}

static void view_property_changed(WebKitWebView *view, GParamSpec *property, Tab *tab)
{
    if (g_str_equal(property->name, "title")) {
        const char *title = webkit_web_view_get_title(view);
        g_free(tab->title);
        tab->title = title && *title ? g_strdup(title) : NULL;
        update_title(tab);
    } else if (g_str_equal(property->name, "is-playing-audio")) {
        gtk_widget_set_visible(tab->audio, webkit_web_view_is_playing_audio(view));
        tab->last_active = g_get_monotonic_time();
    } else if (tab->browser->active == tab) {
        update_controls(tab->browser);
    }
}

static void history_changed(WebKitBackForwardList *history,
                            WebKitBackForwardListItem *item, GList *removed, Tab *tab)
{
    if (tab->browser->active == tab)
        update_controls(tab->browser);
    (void)history;
    (void)item;
    (void)removed;
}

static gboolean load_failed(WebKitWebView *view, WebKitLoadEvent event,
                            const char *uri, GError *error, Tab *tab)
{
    if (!g_error_matches(error, WEBKIT_NETWORK_ERROR, WEBKIT_NETWORK_ERROR_CANCELLED) &&
        !g_error_matches(error, WEBKIT_POLICY_ERROR,
                         WEBKIT_POLICY_ERROR_FRAME_LOAD_INTERRUPTED_BY_POLICY_CHANGE)) {
        set_status(tab, STATUS_LOAD_FAILED, error->message);
    }
    (void)view;
    (void)event;
    (void)uri;
    return TRUE;
}

static gboolean tls_failed(WebKitWebView *view, const char *uri, GTlsCertificate *certificate,
                           GTlsCertificateFlags errors, Tab *tab)
{
    set_status(tab, STATUS_INVALID_CERTIFICATE, NULL);
    (void)view;
    (void)uri;
    (void)certificate;
    (void)errors;
    return TRUE;
}

static void process_terminated(WebKitWebView *view,
                               WebKitWebProcessTerminationReason reason, Tab *tab)
{
    set_status(tab, STATUS_PROCESS_ENDED, NULL);
    if (tab->browser->active == tab)
        update_controls(tab->browser);
    (void)view;
    (void)reason;
}

static gboolean web_uri(const char *uri)
{
    g_autoptr(GUri) parsed = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, NULL);
    if (!parsed || !g_uri_get_host(parsed) || !*g_uri_get_host(parsed))
        return FALSE;
    const char *scheme = g_uri_get_scheme(parsed);
    return g_str_equal(scheme, "http") || g_str_equal(scheme, "https");
}

static char *address_to_uri(const char *address)
{
    if (web_uri(address))
        return g_strdup(address);
    if (strstr(address, "://"))
        return NULL;

    if (!strpbrk(address, " \t\n\r")) {
        g_autofree char *candidate = g_strconcat("https://", address, NULL);
        g_autoptr(GUri) parsed = g_uri_parse(candidate, G_URI_FLAGS_NONE, NULL);
        const char *host = parsed ? g_uri_get_host(parsed) : NULL;
        if (host && !g_uri_get_userinfo(parsed)) {
            g_autoptr(GInetAddress) ip = g_inet_address_new_from_string(host);
            if (g_ascii_strcasecmp(host, "localhost") == 0 || ip ||
                strchr(host, '.') || g_uri_get_port(parsed) != -1) {
                if (g_ascii_strcasecmp(host, "localhost") == 0 ||
                    (ip && g_inet_address_get_is_loopback(ip)))
                    return g_strconcat("http://", address, NULL);
                return g_steal_pointer(&candidate);
            }
        }
    }
    g_autofree char *query = g_uri_escape_string(address, NULL, FALSE);
    return g_strconcat("https://duckduckgo.com/?q=", query, NULL);
}

static void save_chosen(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(WebKitDownload) download = data;
    g_autoptr(GFile) file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), result, NULL);
    g_autofree char *path = file ? g_file_get_path(file) : NULL;
    if (path) {
        webkit_download_set_allow_overwrite(download, TRUE);
        webkit_download_set_destination(download, path);
    } else {
        webkit_download_cancel(download);
    }
}

static gboolean choose_destination(WebKitDownload *download, const char *filename,
                                   GtkWindow *window)
{
    g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
    Browser *browser = g_object_get_data(G_OBJECT(window), "browser");
    gtk_file_dialog_set_title(dialog, localized(browser, "Save download", "Download speichern"));
    g_autofree char *basename = g_path_get_basename(filename);
    gtk_file_dialog_set_initial_name(dialog, basename);
    const char *folder = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    if (folder && g_file_test(folder, G_FILE_TEST_IS_DIR)) {
        g_autoptr(GFile) directory = g_file_new_for_path(folder);
        gtk_file_dialog_set_initial_folder(dialog, directory);
    }
    gtk_file_dialog_save(dialog, window, NULL, save_chosen, g_object_ref(download));
    return TRUE;
}

static void download_failed(WebKitDownload *download, GError *error, GtkWindow *window)
{
    if (!g_error_matches(error, WEBKIT_DOWNLOAD_ERROR, WEBKIT_DOWNLOAD_ERROR_CANCELLED_BY_USER)) {
        Browser *browser = g_object_get_data(G_OBJECT(window), "browser");
        if (browser->active)
            set_status(browser->active, STATUS_DOWNLOAD_FAILED, error->message);
    }
    (void)download;
}

static void download_started(WebKitNetworkSession *session, WebKitDownload *download,
                             GtkWindow *window)
{
    g_signal_connect_object(download, "decide-destination", G_CALLBACK(choose_destination), window, 0);
    g_signal_connect_object(download, "failed", G_CALLBACK(download_failed), window, 0);
    (void)session;
}

typedef struct {
    WebKitPermissionRequest *request;
    GCancellable *cancellable;
} MediaPrompt;

static void media_chosen(GObject *source, GAsyncResult *result, gpointer data)
{
    MediaPrompt *prompt = data;
    int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL);
    if (choice == 1 && !g_cancellable_is_cancelled(prompt->cancellable))
        webkit_permission_request_allow(prompt->request);
    else
        webkit_permission_request_deny(prompt->request);
    g_object_unref(prompt->request);
    g_object_unref(prompt->cancellable);
    g_free(prompt);
}

static gboolean permission_requested(WebKitWebView *view, WebKitPermissionRequest *request, Tab *tab)
{
    if (!WEBKIT_IS_USER_MEDIA_PERMISSION_REQUEST(request) || tab->browser->active != tab) {
        webkit_permission_request_deny(request);
        return TRUE;
    }

    WebKitUserMediaPermissionRequest *media = WEBKIT_USER_MEDIA_PERMISSION_REQUEST(request);
    gboolean audio = webkit_user_media_permission_is_for_audio_device(media);
    gboolean video = webkit_user_media_permission_is_for_video_device(media);
    if (webkit_user_media_permission_is_for_display_device(media) || (!audio && !video)) {
        webkit_permission_request_deny(request);
        return TRUE;
    }

    Browser *browser = tab->browser;
    const char *device = audio && video ? localized(browser, "camera and microphone", "Kamera und Mikrofon") :
        audio ? localized(browser, "microphone", "Mikrofon") : localized(browser, "camera", "Kamera");
    const char *uri = webkit_web_view_get_uri(view);
    g_autoptr(GUri) origin = uri ? g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, NULL) : NULL;
    const char *host = origin ? g_uri_get_host(origin) : NULL;
    clear_permission(tab);
    tab->permission = g_cancellable_new();
    MediaPrompt *prompt = g_new(MediaPrompt, 1);
    prompt->request = g_object_ref(request);
    prompt->cancellable = g_object_ref(tab->permission);
    g_autoptr(GtkAlertDialog) dialog = gtk_alert_dialog_new(
        localized(browser, "Allow access to the %s?", "Zugriff auf %s erlauben?"), device);
    g_autofree char *detail = g_strdup_printf(
        localized(browser, "Content in the tab for %s is requesting access.",
                  "Ein Inhalt im Tab von %s fragt nach Zugriff."),
        host ? host : localized(browser, "this website", "dieser Website"));
    const char *buttons[] = {
        localized(browser, "Deny", "Ablehnen"),
        localized(browser, "Allow", "Erlauben"),
        NULL
    };
    gtk_alert_dialog_set_detail(dialog, detail);
    gtk_alert_dialog_set_buttons(dialog, buttons);
    gtk_alert_dialog_set_default_button(dialog, 0);
    gtk_alert_dialog_set_cancel_button(dialog, 0);
    gtk_alert_dialog_choose(dialog, tab->browser->window, tab->permission, media_chosen, prompt);
    return TRUE;
}

static gboolean decide_policy(WebKitWebView *view, WebKitPolicyDecision *decision,
                              WebKitPolicyDecisionType type, Tab *tab)
{
    if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
        WebKitResponsePolicyDecision *response = WEBKIT_RESPONSE_POLICY_DECISION(decision);
        if (webkit_response_policy_decision_is_main_frame_main_resource(response) &&
            !webkit_response_policy_decision_is_mime_type_supported(response)) {
            webkit_policy_decision_download(decision);
            return TRUE;
        }
        return FALSE;
    }

    WebKitNavigationAction *action = webkit_navigation_policy_decision_get_navigation_action(
        WEBKIT_NAVIGATION_POLICY_DECISION(decision));
    gboolean new_window = type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION;
    gboolean new_tab_link = webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED &&
        ((webkit_navigation_action_get_modifiers(action) & GDK_CONTROL_MASK) ||
         webkit_navigation_action_get_mouse_button(action) == GDK_BUTTON_MIDDLE);
    if (!new_window && !new_tab_link)
        return FALSE;
    WebKitURIRequest *request = webkit_navigation_action_get_request(action);
    g_autofree char *uri = g_strdup(webkit_uri_request_get_uri(request));
    webkit_policy_decision_ignore(decision);
    if (webkit_navigation_action_is_user_gesture(action) && uri && web_uri(uri))
        submit(new_tab(tab->browser, -1, NULL), uri);
    (void)view;
    return TRUE;
}

static void ensure_engine(Browser *browser)
{
    if (browser->context)
        return;
    browser->context = webkit_web_context_new();
    webkit_web_context_set_cache_model(browser->context, WEBKIT_CACHE_MODEL_DOCUMENT_VIEWER);
    browser->session = webkit_network_session_new_ephemeral();
    webkit_network_session_set_tls_errors_policy(browser->session, WEBKIT_TLS_ERRORS_POLICY_FAIL);
    g_signal_connect_object(browser->session, "download-started",
                            G_CALLBACK(download_started), browser->window, 0);
    browser->content_manager = webkit_user_content_manager_new();
}

static WebKitWebView *create_view(Tab *tab)
{
    Browser *browser = tab->browser;
    ensure_engine(browser);
    tab->view = g_object_new(WEBKIT_TYPE_WEB_VIEW,
                            "web-context", browser->context, "network-session", browser->session,
                            "user-content-manager", browser->content_manager, NULL);
    WebKitSettings *settings = webkit_web_view_get_settings(tab->view);
    webkit_settings_set_enable_page_cache(settings, FALSE);
    webkit_settings_set_enable_media_stream(settings, TRUE);
    g_object_set_data_full(G_OBJECT(tab->view), "tab-token", g_object_ref(tab->token), g_object_unref);
    g_signal_connect(tab->view, "load-changed", G_CALLBACK(page_changed), tab);
    g_signal_connect(tab->view, "load-failed", G_CALLBACK(load_failed), tab);
    g_signal_connect(tab->view, "load-failed-with-tls-errors", G_CALLBACK(tls_failed), tab);
    g_signal_connect(tab->view, "permission-request", G_CALLBACK(permission_requested), tab);
    g_signal_connect(tab->view, "notify::title", G_CALLBACK(view_property_changed), tab);
    g_signal_connect(tab->view, "notify::is-loading", G_CALLBACK(view_property_changed), tab);
    g_signal_connect(tab->view, "notify::estimated-load-progress", G_CALLBACK(view_property_changed), tab);
    g_signal_connect(tab->view, "notify::is-playing-audio", G_CALLBACK(view_property_changed), tab);
    g_signal_connect(tab->view, "web-process-terminated", G_CALLBACK(process_terminated), tab);
    g_signal_connect(tab->view, "decide-policy", G_CALLBACK(decide_policy), tab);
    g_signal_connect(webkit_web_view_get_back_forward_list(tab->view), "changed",
                     G_CALLBACK(history_changed), tab);
    gtk_stack_add_child(browser->content, GTK_WIDGET(tab->view));
    return tab->view;
}

static void drop_view(Tab *tab)
{
    clear_permission(tab);
    if (!tab->view)
        return;
    WebKitWebView *view = tab->view;
    tab->view = NULL;
    g_signal_handlers_disconnect_by_data(webkit_web_view_get_back_forward_list(view), tab);
    g_signal_handlers_disconnect_by_data(view, tab);
    gtk_stack_remove(tab->browser->content, GTK_WIDGET(view));
}

static WebKitWebView *wake_view(Tab *tab)
{
    WebKitWebView *view = create_view(tab);
    if (tab->history) {
        webkit_web_view_restore_session_state(view, tab->history);
        g_clear_pointer(&tab->history, webkit_web_view_session_state_unref);
        WebKitBackForwardListItem *item = webkit_back_forward_list_get_current_item(
            webkit_web_view_get_back_forward_list(view));
        if (item) {
            webkit_web_view_go_to_back_forward_list_item(view, item);
            return view;
        }
    }
    if (tab->uri)
        webkit_web_view_load_uri(view, tab->uri);
    return view;
}

static void apply_blocker(Browser *browser)
{
    if (!browser->filter)
        return;
    if (gtk_toggle_button_get_active(browser->blocker))
        webkit_user_content_manager_add_filter(browser->content_manager, browser->filter);
    else
        webkit_user_content_manager_remove_filter_by_id(browser->content_manager, BLOCKER_FILTER_ID);
}

static void update_blocker_button(Browser *browser)
{
    gboolean active = gtk_toggle_button_get_active(browser->blocker);
    const char *label = active ? localized(browser, "Blocker on", "Blocker an") :
        localized(browser, "Blocker off", "Blocker aus");
    if (active && browser->filter_loading)
        label = localized(browser, "Loading blocker…", "Blocker lädt …");
    gtk_button_set_label(GTK_BUTTON(browser->blocker), label);
    gtk_widget_set_tooltip_text(GTK_WIDGET(browser->blocker),
        browser->filter_failed ?
            localized(browser, "Could not load the blocker. Click to retry.",
                      "Blocker konnte nicht geladen werden. Klicken zum Wiederholen.") :
            localized(browser, "Toggle ad and tracker blocking. Reload open pages to apply the change.",
                      "Werbe- und Trackerblocker umschalten. Lade offene Seiten neu, um die Änderung anzuwenden."));
}

static void continue_navigation(Browser *browser)
{
    int count = gtk_notebook_get_n_pages(browser->tabs);
    for (int i = 0; i < count; i++)
        navigate_pending(tab_at(browser, i));
    if (browser->active && browser->active->uri && !browser->active->view)
        show_tab(browser->active, FALSE);
}

static void blocker_compiled(GObject *source, GAsyncResult *result, gpointer data)
{
    GWeakRef *window_ref = data;
    g_autoptr(GtkWindow) window = g_weak_ref_get(window_ref);
    g_weak_ref_clear(window_ref);
    g_free(window_ref);

    g_autoptr(GError) error = NULL;
    WebKitUserContentFilter *filter = webkit_user_content_filter_store_save_finish(
        WEBKIT_USER_CONTENT_FILTER_STORE(source), result, &error);
    if (!window || !gtk_window_get_application(window)) {
        g_clear_pointer(&filter, webkit_user_content_filter_unref);
        return;
    }

    Browser *browser = g_object_get_data(G_OBJECT(window), "browser");
    if (browser->closing) {
        g_clear_pointer(&filter, webkit_user_content_filter_unref);
        return;
    }
    browser->filter_loading = FALSE;
    browser->filter = filter;
    browser->filter_failed = filter == NULL;
    if (!filter) {
        g_warning("Could not compile the content filter: %s", error->message);
        if (gtk_toggle_button_get_active(browser->blocker))
            gtk_toggle_button_set_active(browser->blocker, FALSE);
        update_blocker_button(browser);
        return;
    }
    apply_blocker(browser);
    update_blocker_button(browser);
    continue_navigation(browser);
}

static void prepare_blocker(Browser *browser)
{
    if (browser->filter || browser->filter_loading)
        return;
    ensure_engine(browser);
    browser->filter_loading = TRUE;
    browser->filter_failed = FALSE;
    update_blocker_button(browser);
    g_autofree char *path = g_build_filename(g_get_user_cache_dir(), "binswer", "content-filters", NULL);
    g_autoptr(WebKitUserContentFilterStore) store = webkit_user_content_filter_store_new(path);
    g_autoptr(GBytes) rules = g_bytes_new_static(blocker_rules, sizeof(blocker_rules) - 1);
    GWeakRef *window_ref = g_new(GWeakRef, 1);
    g_weak_ref_init(window_ref, browser->window);
    webkit_user_content_filter_store_save(store, BLOCKER_FILTER_ID, rules, NULL,
                                         blocker_compiled, window_ref);
}

static gboolean wait_for_blocker(Browser *browser)
{
    if (!gtk_toggle_button_get_active(browser->blocker) || browser->filter)
        return FALSE;
    prepare_blocker(browser);
    return TRUE;
}

static void blocker_toggled(GtkToggleButton *button, Browser *browser)
{
    update_blocker_button(browser);
    apply_blocker(browser);
    if (gtk_toggle_button_get_active(button)) {
        if (browser->context)
            prepare_blocker(browser);
    } else {
        continue_navigation(browser);
    }
}

static void navigate_pending(Tab *tab)
{
    if (tab->pending_reload) {
        tab->pending_reload = FALSE;
        if (tab->view)
            webkit_web_view_reload(tab->view);
    }
    if (!tab->pending_uri)
        return;
    g_free(tab->uri);
    tab->uri = g_steal_pointer(&tab->pending_uri);
    WebKitWebView *view = tab->view ? tab->view : create_view(tab);
    g_clear_pointer(&tab->history, webkit_web_view_session_state_unref);
    update_title(tab);
    update_address(tab);
    if (tab->browser->active == tab) {
        gtk_stack_set_visible_child(tab->browser->content, GTK_WIDGET(view));
        gtk_widget_grab_focus(GTK_WIDGET(view));
    }
    webkit_web_view_load_uri(view, tab->uri);
}

static void submit(Tab *tab, const char *input)
{
    g_autofree char *address = g_strdup(input);
    if (!*g_strstrip(address))
        return;
    g_autofree char *uri = address_to_uri(address);
    if (!uri) {
        set_status(tab, STATUS_INVALID_ADDRESS, NULL);
        return;
    }
    g_free(tab->pending_uri);
    tab->pending_reload = FALSE;
    tab->pending_uri = g_steal_pointer(&uri);
    if (!wait_for_blocker(tab->browser))
        navigate_pending(tab);
}

static void show_tab(Tab *tab, gboolean focus)
{
    Browser *browser = tab->browser;
    if (browser->active && browser->active != tab) {
        browser->active->last_active = g_get_monotonic_time();
        clear_permission(browser->active);
    }
    browser->active = tab;
    tab->last_active = g_get_monotonic_time();
    if (!tab->view && tab->uri && !tab->pending_uri && !wait_for_blocker(browser))
        wake_view(tab);
    GtkWidget *page = tab->view ? GTK_WIDGET(tab->view) : browser->home;
    gtk_stack_set_visible_child(browser->content, page);
    if (!tab->view)
        gtk_editable_set_text(GTK_EDITABLE(browser->search), "");
    update_address(tab);
    update_title(tab);
    show_status(browser);
    update_controls(browser);
    if (focus)
        gtk_widget_grab_focus(tab->view ? page : GTK_WIDGET(browser->search));
}

static gboolean unload_inactive(gpointer data)
{
    Browser *browser = data;
    gint64 now = g_get_monotonic_time();
    int count = gtk_notebook_get_n_pages(browser->tabs);
    for (int i = 0; i < count; i++) {
        Tab *tab = tab_at(browser, i);
        WebKitWebView *view = tab->view;
        if (tab == browser->active || !view || now - tab->last_active < IDLE_TIMEOUT ||
            webkit_web_view_is_loading(view) || webkit_web_view_is_playing_audio(view) ||
            webkit_web_view_get_camera_capture_state(view) != WEBKIT_MEDIA_CAPTURE_STATE_NONE ||
            webkit_web_view_get_microphone_capture_state(view) != WEBKIT_MEDIA_CAPTURE_STATE_NONE)
            continue;
        tab->history = webkit_web_view_get_session_state(view);
        drop_view(tab);
    }
    return G_SOURCE_CONTINUE;
}
static void close_tab(Tab *tab)
{
    Browser *browser = tab->browser;
    int position = gtk_notebook_page_num(browser->tabs, tab->token);
    ClosedTab *closed = g_new0(ClosedTab, 1);
    closed->uri = g_strdup(tab->pending_uri ? tab->pending_uri : tab->uri);
    closed->title = g_strdup(tab->title);
    if (!tab->pending_uri) {
        if (tab->view)
            closed->history = webkit_web_view_get_session_state(tab->view);
        else if (tab->history)
            closed->history = webkit_web_view_session_state_ref(tab->history);
    }
    closed->position = position;
    g_queue_push_head(&browser->closed, closed);
    if (browser->closed.length > CLOSED_LIMIT)
        closed_tab_free(g_queue_pop_tail(&browser->closed));

    gboolean was_active = browser->active == tab;
    if (was_active)
        browser->active = NULL;
    drop_view(tab);
    gtk_notebook_remove_page(browser->tabs, position);
    if (!gtk_notebook_get_n_pages(browser->tabs))
        new_tab(browser, -1, NULL);
    else if (was_active)
        show_tab(tab_at(browser, gtk_notebook_get_current_page(browser->tabs)), TRUE);
}

static void tab_close_clicked(GtkButton *button, Tab *tab)
{
    close_tab(tab);
    (void)button;
}

static GtkButton *icon_button(const char *icon)
{
    return GTK_BUTTON(gtk_button_new_from_icon_name(icon));
}

static void localize_tab(Tab *tab)
{
    Browser *browser = tab->browser;
    gtk_widget_set_tooltip_text(tab->audio, localized(browser, "Playing audio", "Audio wird abgespielt"));
    set_hint(GTK_WIDGET(tab->close), localized(browser, "Close tab (Ctrl+W)", "Tab schließen (Strg+W)"));
    update_title(tab);
}

static void localize_interface(Browser *browser)
{
    set_hint(GTK_WIDGET(browser->add),
             localized(browser, "New tab (Ctrl+T)", "Neuer Tab (Strg+T)"));
    set_hint(GTK_WIDGET(browser->back),
             localized(browser, "Back (Alt+Left)", "Zurück (Alt+Links)"));
    set_hint(GTK_WIDGET(browser->forward),
             localized(browser, "Forward (Alt+Right)", "Vorwärts (Alt+Rechts)"));
    set_hint(GTK_WIDGET(browser->language_menu), localized(browser, "Language", "Sprache"));
    const char *search = localized(browser, "Search with DuckDuckGo", "Mit DuckDuckGo suchen");
    gtk_entry_set_placeholder_text(browser->search, search);
    gtk_accessible_update_property(GTK_ACCESSIBLE(browser->search), GTK_ACCESSIBLE_PROPERTY_LABEL, search, -1);
    const char *address = localized(browser, "Address or search", "Adresse oder Suche");
    gtk_entry_set_placeholder_text(browser->address, address);
    gtk_accessible_update_property(GTK_ACCESSIBLE(browser->address), GTK_ACCESSIBLE_PROPERTY_LABEL, address, -1);
    int count = gtk_notebook_get_n_pages(browser->tabs);
    for (int i = 0; i < count; i++)
        localize_tab(tab_at(browser, i));
    update_blocker_button(browser);
    update_controls(browser);
    show_status(browser);
}

static void language_changed(GtkDropDown *menu, GParamSpec *property, Browser *browser)
{
    guint selected = gtk_drop_down_get_selected(menu);
    if (selected > LANGUAGE_GERMAN || selected == browser->language)
        return;

    browser->language = selected;
    localize_interface(browser);
    g_autoptr(GError) error = NULL;
    if (!save_language(browser->language, &error) && browser->active)
        set_status(browser->active, STATUS_PREFERENCES_FAILED, error->message);
    (void)property;
}

static Tab *new_tab(Browser *browser, int position, ClosedTab *closed)
{
    Tab *tab = g_new0(Tab, 1);
    tab->browser = browser;
    tab->last_active = g_get_monotonic_time();
    if (closed) {
        tab->uri = g_steal_pointer(&closed->uri);
        tab->title = g_steal_pointer(&closed->title);
        tab->history = g_steal_pointer(&closed->history);
    }
    tab->token = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    g_object_set_data_full(G_OBJECT(tab->token), "tab", tab, tab_free);
    GtkWidget *chip = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    tab->audio = gtk_image_new_from_icon_name("audio-volume-high-symbolic");
    gtk_widget_set_visible(tab->audio, FALSE);
    gtk_box_append(GTK_BOX(chip), tab->audio);
    tab->label = GTK_LABEL(gtk_label_new(NULL));
    gtk_label_set_width_chars(tab->label, 11);
    gtk_label_set_max_width_chars(tab->label, 17);
    gtk_label_set_xalign(tab->label, 0);
    gtk_label_set_ellipsize(tab->label, PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(chip), GTK_WIDGET(tab->label));
    tab->close = icon_button("window-close-symbolic");
    gtk_widget_add_css_class(GTK_WIDGET(tab->close), "flat");
    g_signal_connect(tab->close, "clicked", G_CALLBACK(tab_close_clicked), tab);
    gtk_box_append(GTK_BOX(chip), GTK_WIDGET(tab->close));
    localize_tab(tab);

    int index = gtk_notebook_insert_page(browser->tabs, tab->token, chip, position);
    gtk_notebook_set_tab_reorderable(browser->tabs, tab->token, TRUE);
    gtk_notebook_set_current_page(browser->tabs, index);
    if (browser->active != tab)
        show_tab(tab, TRUE);
    return tab;
}

static void tab_switched(GtkNotebook *notebook, GtkWidget *token, guint page, Browser *browser)
{
    if (!browser->closing)
        show_tab(g_object_get_data(G_OBJECT(token), "tab"), TRUE);
    (void)notebook;
    (void)page;
}

static void new_tab_clicked(GtkButton *button, Browser *browser)
{
    new_tab(browser, -1, NULL);
    (void)button;
}

static void entry_activated(GtkEntry *entry, Browser *browser)
{
    if (browser->active)
        submit(browser->active, gtk_editable_get_text(GTK_EDITABLE(entry)));
}

static WebKitWebView *selected_view(Browser *browser)
{
    return browser->active ? browser->active->view : NULL;
}

static void back_clicked(GtkButton *button, Browser *browser)
{
    WebKitWebView *view = selected_view(browser);
    if (view)
        webkit_web_view_go_back(view);
    (void)button;
}

static void forward_clicked(GtkButton *button, Browser *browser)
{
    WebKitWebView *view = selected_view(browser);
    if (view)
        webkit_web_view_go_forward(view);
    (void)button;
}

static void reload_page(Browser *browser)
{
    WebKitWebView *view = selected_view(browser);
    if (!view)
        return;
    if (wait_for_blocker(browser))
        browser->active->pending_reload = TRUE;
    else
        webkit_web_view_reload(view);
}

static void reload_clicked(GtkButton *button, Browser *browser)
{
    WebKitWebView *view = selected_view(browser);
    if (view && webkit_web_view_is_loading(view))
        webkit_web_view_stop_loading(view);
    else
        reload_page(browser);
    (void)button;
}

static gboolean shortcut(GtkEventControllerKey *controller, guint key, guint code,
                         GdkModifierType modifiers, Browser *browser)
{
    modifiers &= gtk_accelerator_get_default_mod_mask();
    key = gdk_keyval_to_lower(key);
    if (modifiers == GDK_CONTROL_MASK) {
        switch (key) {
        case GDK_KEY_l:
            gtk_widget_grab_focus(GTK_WIDGET(browser->address));
            gtk_editable_select_region(GTK_EDITABLE(browser->address), 0, -1);
            return TRUE;
        case GDK_KEY_t:
            new_tab(browser, -1, NULL);
            return TRUE;
        case GDK_KEY_w:
            if (browser->active)
                close_tab(browser->active);
            return TRUE;
        case GDK_KEY_r:
            reload_page(browser);
            return TRUE;
        default:
            break;
        }
    }
    if ((modifiers & GDK_CONTROL_MASK) &&
        !(modifiers & ~(GDK_CONTROL_MASK | GDK_SHIFT_MASK)) &&
        (key == GDK_KEY_Tab || key == GDK_KEY_ISO_Left_Tab)) {
        int count = gtk_notebook_get_n_pages(browser->tabs);
        int index = gtk_notebook_get_current_page(browser->tabs);
        int direction = modifiers & GDK_SHIFT_MASK ? -1 : 1;
        if (count > 1)
            gtk_notebook_set_current_page(browser->tabs, (index + direction + count) % count);
        return TRUE;
    }
    if (modifiers == (GDK_CONTROL_MASK | GDK_SHIFT_MASK) && key == GDK_KEY_t) {
        ClosedTab *closed = g_queue_pop_head(&browser->closed);
        if (closed) {
            new_tab(browser, closed->position, closed);
            closed_tab_free(closed);
        }
        return TRUE;
    }
    if (modifiers == GDK_ALT_MASK && key == GDK_KEY_Left) {
        back_clicked(NULL, browser);
        return TRUE;
    }
    if (modifiers == GDK_ALT_MASK && key == GDK_KEY_Right) {
        forward_clicked(NULL, browser);
        return TRUE;
    }
    if (modifiers == 0 && key == GDK_KEY_F5) {
        reload_page(browser);
        return TRUE;
    }
    WebKitWebView *view = selected_view(browser);
    if (modifiers == 0 && key == GDK_KEY_Escape && view && webkit_web_view_is_loading(view)) {
        webkit_web_view_stop_loading(view);
        return TRUE;
    }
    (void)controller;
    (void)code;
    return FALSE;
}

static GtkWidget *logo(const char *resource, int width, int height)
{
    g_autoptr(GtkSvg) svg = gtk_svg_new_from_resource(resource);
    GtkWidget *picture = gtk_picture_new_for_paintable(GDK_PAINTABLE(svg));
    gtk_picture_set_content_fit(GTK_PICTURE(picture), GTK_CONTENT_FIT_CONTAIN);
    gtk_widget_set_size_request(picture, width, height);
    gtk_accessible_update_property(GTK_ACCESSIBLE(picture), GTK_ACCESSIBLE_PROPERTY_LABEL, "B2k", -1);
    return picture;
}

static GtkWidget *create_home(Browser *browser)
{
    GtkWidget *home = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(home, "home");
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_halign(panel, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(panel, GTK_ALIGN_CENTER);
    gtk_widget_set_vexpand(panel, TRUE);
    gtk_widget_set_margin_bottom(panel, 48);
    gtk_box_append(GTK_BOX(home), panel);
    gtk_box_append(GTK_BOX(panel), logo(ASSETS "b2k.svg", 277, 112));
    browser->search = GTK_ENTRY(gtk_entry_new());
    gtk_widget_set_size_request(GTK_WIDGET(browser->search), 330, -1);
    gtk_entry_set_icon_from_icon_name(browser->search, GTK_ENTRY_ICON_PRIMARY, "edit-find-symbolic");
    g_signal_connect(browser->search, "activate", G_CALLBACK(entry_activated), browser);
    gtk_box_append(GTK_BOX(panel), GTK_WIDGET(browser->search));
    return home;
}

static gboolean close_window(GtkWindow *window, Browser *browser)
{
    browser->closing = TRUE;
    if (browser->idle_timer) {
        g_source_remove(browser->idle_timer);
        browser->idle_timer = 0;
    }
    int count = gtk_notebook_get_n_pages(browser->tabs);
    for (int i = 0; i < count; i++)
        drop_view(tab_at(browser, i));
    (void)window;
    return FALSE;
}

static void activate(GtkApplication *app, gpointer data)
{
    GtkWindow *existing = gtk_application_get_active_window(app);
    if (existing) {
        gtk_window_present(existing);
        return;
    }

    GtkSettings *settings = gtk_settings_get_default();
    /* A static caret avoids a display-rate GTK frame clock in focused browser fields. */
    g_object_set(settings, "gtk-interface-color-scheme", GTK_INTERFACE_COLOR_SCHEME_DARK,
                 "gtk-cursor-blink", FALSE, NULL);
    g_autoptr(GtkCssProvider) css = gtk_css_provider_new();
    gtk_css_provider_load_from_resource(css, ASSETS "binswer.css");
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    Browser *browser = g_new0(Browser, 1);
    browser->language = read_language();
    browser->window = GTK_WINDOW(gtk_application_window_new(app));
    g_object_set_data_full(G_OBJECT(browser->window), "browser", browser, browser_free);
    gtk_widget_add_css_class(GTK_WIDGET(browser->window), "binswer");
    gtk_window_set_title(browser->window, "binswer");
    gtk_window_set_icon_name(browser->window, APP_ID);
    gtk_window_set_default_size(browser->window, 1100, 730);
    g_signal_connect(browser->window, "close-request", G_CALLBACK(close_window), browser);

    GtkWidget *layout = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(browser->window, layout);

    browser->tabs = GTK_NOTEBOOK(gtk_notebook_new());
    gtk_widget_add_css_class(GTK_WIDGET(browser->tabs), "tabstrip");
    gtk_notebook_set_show_border(browser->tabs, FALSE);
    gtk_notebook_set_scrollable(browser->tabs, TRUE);
    g_autoptr(GtkSvg) duck = gtk_svg_new_from_resource(ASSETS "duck.svg");
    GtkWidget *mini_logo = gtk_image_new_from_paintable(GDK_PAINTABLE(duck));
    gtk_image_set_pixel_size(GTK_IMAGE(mini_logo), 26);
    gtk_widget_set_margin_end(mini_logo, 8);
    gtk_notebook_set_action_widget(browser->tabs, mini_logo, GTK_PACK_START);
    browser->add = icon_button("list-add-symbolic");
    gtk_widget_add_css_class(GTK_WIDGET(browser->add), "flat");
    g_signal_connect(browser->add, "clicked", G_CALLBACK(new_tab_clicked), browser);
    gtk_notebook_set_action_widget(browser->tabs, GTK_WIDGET(browser->add), GTK_PACK_END);
    gtk_box_append(GTK_BOX(layout), GTK_WIDGET(browser->tabs));

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(toolbar, "toolbar");
    gtk_box_append(GTK_BOX(layout), toolbar);
    browser->back = icon_button("go-previous-symbolic");
    browser->forward = icon_button("go-next-symbolic");
    browser->reload = icon_button("view-refresh-symbolic");
    gtk_widget_add_css_class(GTK_WIDGET(browser->back), "nav");
    gtk_widget_add_css_class(GTK_WIDGET(browser->forward), "nav");
    gtk_widget_add_css_class(GTK_WIDGET(browser->reload), "nav");
    g_signal_connect(browser->back, "clicked", G_CALLBACK(back_clicked), browser);
    g_signal_connect(browser->forward, "clicked", G_CALLBACK(forward_clicked), browser);
    g_signal_connect(browser->reload, "clicked", G_CALLBACK(reload_clicked), browser);
    gtk_box_append(GTK_BOX(toolbar), GTK_WIDGET(browser->back));
    gtk_box_append(GTK_BOX(toolbar), GTK_WIDGET(browser->forward));
    gtk_box_append(GTK_BOX(toolbar), GTK_WIDGET(browser->reload));

    browser->address = GTK_ENTRY(gtk_entry_new());
    gtk_widget_set_hexpand(GTK_WIDGET(browser->address), TRUE);
    g_signal_connect(browser->address, "activate", G_CALLBACK(entry_activated), browser);
    gtk_box_append(GTK_BOX(toolbar), GTK_WIDGET(browser->address));

    browser->blocker = GTK_TOGGLE_BUTTON(gtk_toggle_button_new());
    gtk_widget_add_css_class(GTK_WIDGET(browser->blocker), "blocker");
    gtk_toggle_button_set_active(browser->blocker, TRUE);
    update_blocker_button(browser);
    g_signal_connect(browser->blocker, "toggled", G_CALLBACK(blocker_toggled), browser);
    gtk_box_append(GTK_BOX(toolbar), GTK_WIDGET(browser->blocker));

    const char *languages[] = { "English", "Deutsch", NULL };
    browser->language_menu = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(languages));
    gtk_drop_down_set_selected(browser->language_menu, browser->language);
    g_signal_connect(browser->language_menu, "notify::selected", G_CALLBACK(language_changed), browser);
    gtk_box_append(GTK_BOX(toolbar), GTK_WIDGET(browser->language_menu));

    browser->status = GTK_LABEL(gtk_label_new(NULL));
    gtk_label_set_wrap(browser->status, TRUE);
    gtk_label_set_xalign(browser->status, 0);
    gtk_widget_add_css_class(GTK_WIDGET(browser->status), "status");
    gtk_box_append(GTK_BOX(layout), GTK_WIDGET(browser->status));
    browser->content = GTK_STACK(gtk_stack_new());
    gtk_widget_set_vexpand(GTK_WIDGET(browser->content), TRUE);
    gtk_box_append(GTK_BOX(layout), GTK_WIDGET(browser->content));
    browser->home = create_home(browser);
    gtk_stack_add_child(browser->content, browser->home);
    localize_interface(browser);

    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(shortcut), browser);
    gtk_widget_add_controller(GTK_WIDGET(browser->window), keys);
    g_signal_connect(browser->tabs, "switch-page", G_CALLBACK(tab_switched), browser);
    new_tab(browser, -1, NULL);
    browser->idle_timer = g_timeout_add_seconds(10, unload_inactive, browser);
    gtk_window_present(browser->window);
    (void)data;
}

int main(int argc, char **argv)
{
    /* GTK's OpenGL renderer used less idle CPU on the target desktop. */
    g_setenv("GSK_RENDERER", "gl", FALSE);
    g_set_application_name("binswer");
    g_autoptr(GtkApplication) app = gtk_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    return g_application_run(G_APPLICATION(app), argc, argv);
}
