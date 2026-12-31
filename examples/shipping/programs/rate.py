import json, sys
kg, urgent = float(sys.argv[1]), sys.argv[2] == "true"
print(json.dumps({"price": round((4 + kg) * (2 if urgent else 1), 2)}))
