# ---------- Imports ----------
import requests                                   # talks to ThingSpeak
import streamlit as st
from streamlit_autorefresh import st_autorefresh  # reloads the page automatically

# ---------- Settings ----------
FOOD_LIMIT = 20   # shelf weight above this (grams) = food present

# Reason codes the ESP32 sends for failed logins
REASONS = {0: "OK", 1: "Unknown card", 2: "Wrong PIN", 3: "Locked out"}


# ---------- Talking to ThingSpeak ----------
def get_field_value(api_key, channel_number, field_no):
    # Ask ThingSpeak for the newest value of ONE field (returns a number, or None)
    try:
        url = f"https://api.thingspeak.com/channels/{channel_number}/fields/{field_no}.json?api_key={api_key}&results=1"
        response = requests.get(url, timeout=10)
        data = response.json()
        field_value = data['feeds'][0][f'field{field_no}']
        if field_value is None or field_value == "":
            return None
        return float(field_value)
    except Exception as e:
        print(f"Error: {e}")
        return None


def read_latest(field_no):
    # Shortcut for channel A (sensor data), using the key from secrets.toml
    return get_field_value(st.secrets["sensor_read_key"], st.secrets["sensor_channel"], field_no)

def read_event(field_no):
    return get_field_value(st.secrets["event_read_key"], st.secrets["event_channel"], field_no)


def get_access_feeds():
    # Last 100 login attempts from channel C, oldest first
    url = "https://api.thingspeak.com/channels/" + st.secrets["access_channel"] + "/feeds.json"
    r = requests.get(url, params={"api_key": st.secrets["access_read_key"], "results": 100}, timeout=10)
    return r.json()["feeds"]


def send_reply(event_id, code):
    # Sends the user's answer to channel B, which the ESP32 listens to.
    # One number: event_id * 10 + code   (1 = me, 2 = somebody else, 3 = dismiss)
    requests.get(
        "https://api.thingspeak.com/update",
        params={"api_key": st.secrets["reply_write_key"],
                "field1": int(event_id * 10 + code)},
        timeout=10,
    )


# ---------- One section of the page: food alert ----------
def show_food_alert(user_id, shelf_number):
    st.subheader("Food alert")

    # Latest food-removed event from channel A
    event_id = read_event(1)      # alert counter (0 or empty = nothing removed yet)
    shelf = read_event(2)         # which shelf the food was taken from
    grams = read_event(3)         # how many grams were removed

    if event_id is None or event_id == 0 or shelf != shelf_number:
        st.success("No food removed.")
        return

    # Remember in this browser tab that we already answered this alert
    answered_key = "answered_" + str(user_id)
    if st.session_state.get(answered_key) == event_id:
        st.success("Reply sent for the latest alert.")
        return

    st.warning("Your food was taken (" + str(round(grams)) + " g). Was it you?")

    col1, col2, col3 = st.columns(3)
    if col1.button("Yes, it was me", key="me" + str(user_id)):
        send_reply(event_id, 1)
        st.session_state[answered_key] = event_id
        st.success("Thanks, noted.")
    if col2.button("No, somebody else", key="other" + str(user_id)):
        send_reply(event_id, 2)                    # ESP32 blinks red + buzzer
        st.session_state[answered_key] = event_id
        st.error("Alarm triggered on the fridge.")
    if col3.button("Dismiss alarm", key="stop" + str(user_id)):
        send_reply(event_id, 3)                    # ESP32 stops the alarm
        st.session_state[answered_key] = event_id
        st.info("Alarm stopped.")


# ---------- Section: food in the compartment ----------
def show_compartment(weight_field):
    st.subheader("Compartment status")
    weight = read_latest(weight_field)

    if weight is None:
        st.info("No weight data yet.")
    elif weight > FOOD_LIMIT:
        st.success("Food present (" + str(round(weight)) + " g)")
    else:
        st.warning("Compartment empty (" + str(round(weight)) + " g)")


# ---------- Section: login history ----------
def show_access_log(user_id, feeds):
    st.subheader("Access log")

    successes = []   # logins that worked
    failures = []    # attempts that failed

    for f in feeds:
        who = f["field1"]          # user ID (0 = unknown card), as text
        ok = f["field2"]           # 1 = success, 0 = failed, as text
        reason = f["field3"]       # reason code, as text
        when = f["created_at"][:19]   # e.g. "2026-11-18 13:34:23" (already Dubai time)

        if who is None or ok is None:
            continue               # skip incomplete entries

        who = int(float(who))
        ok = int(float(ok))

        # Successful logins of THIS user
        if ok == 1 and who == user_id:
            successes.append({"When": when})

        # Failed attempts on this user's card, plus unknown cards (who = 0)
        if ok == 0 and (who == user_id or who == 0):
            reason_text = REASONS.get(int(float(reason or 0)), "?")
            failures.append({"When": when, "Reason": reason_text})

    # Newest first
    successes.reverse()
    failures.reverse()

    col1, col2 = st.columns(2)
    if len(successes) > 0:
        col1.metric("Last login", successes[0]["When"])
    else:
        col1.metric("Last login", "none yet")
    col2.metric("Failed attempts", len(failures))

    left, right = st.columns(2)
    left.write("Successful logins")
    left.dataframe(successes)
    right.write("Unsuccessful entries")
    right.dataframe(failures)


# ---------- The whole page ----------
def show_user_page(user_id, name, weight_field, shelf_number):
    st.set_page_config(page_title=name, layout="wide")
    st_autorefresh(interval=15000)       # reload every 15 seconds
    st.title(name)

    try:
        feeds = get_access_feeds()
    except Exception as e:
        st.error("Could not reach ThingSpeak: " + str(e))
        return

    show_food_alert(user_id, shelf_number)
    show_compartment(weight_field)
    show_access_log(user_id, feeds)
