#!/usr/bin/env python3
"""A made-up wttr.in report, for tests: make_report.py [UTC seconds] [hours ahead of UTC] [place]
[latitude longitude]"""
import json, sys, time

now = int(sys.argv[1]) if len(sys.argv) > 1 else int(time.time())
ahead = float(sys.argv[2]) if len(sys.argv) > 2 else 9
place = sys.argv[3] if len(sys.argv) > 3 else "Jungnim"
lat, lon = (sys.argv[4], sys.argv[5]) if len(sys.argv) > 5 else ("37.317", "127.096")
local = now + int(ahead * 3600)
fmt = lambda t, f: time.strftime(f, time.gmtime(t))
f = lambda c: str(round(c * 9 / 5 + 32))
sky = [(113, "Clear "), (113, "Clear "), (116, "Partly Cloudy "), (116, "Partly Cloudy "), (119, "Cloudy "),
       (176, "Patchy rain nearby"), (302, "Moderate rain"), (122, "Overcast ")]
days = []
for d in range(3):
    midnight = local - local % 86400 + d * 86400
    hourly = []
    for i in range(8):
        c = [-4, -5, -6, -1, 4, 6, 2, -1][i] + d * 2
        code, desc = sky[(i + d * 3) % 8]
        hourly.append({"time": str(i * 300), "tempC": str(c), "tempF": f(c), "weatherCode": str(code), "weatherDesc": [{"value": desc}],
                       "chanceofrain": str([0, 0, 5, 10, 20, 65, 90, 30][(i + d * 3) % 8]), "chanceofsnow": "0",
                       "precipMM": str([0, 0, 0, 0, 0, 0.4, 3.1, 0.1][(i + d * 3) % 8]), "windspeedKmph": str(8 + i * 2 + d), "winddir16Point": "NNW"})
    days.append({"date": fmt(midnight, "%Y-%m-%d"), "maxtempC": str(6 + d * 2), "maxtempF": f(6 + d * 2), "mintempC": str(-6 + d * 2), "mintempF": f(-6 + d * 2),
                 "astronomy": [{"sunrise": "07:38 AM", "sunset": "05:15 PM"}], "hourly": hourly})
print(json.dumps({
    "current_condition": [{"temp_C": "3", "temp_F": "37", "FeelsLikeC": "-1", "FeelsLikeF": "30", "weatherCode": "116", "weatherDesc": [{"value": "Partly Cloudy "}],
                           "humidity": "48", "uvIndex": "1", "windspeedKmph": "14", "winddir16Point": "NW", "precipMM": "0.0",
                           "localObsDateTime": fmt(local, "%Y-%m-%d %I:%M %p"), "observation_time": fmt(now, "%I:%M %p")}],
    "nearest_area": [{"areaName": [{"value": place}], "country": [{"value": "South Korea"}], "region": [{"value": ""}],
                      "latitude": lat, "longitude": lon}],
    "weather": days}, indent=1))
