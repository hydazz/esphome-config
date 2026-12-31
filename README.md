# esphome-config

Some ESPHome configurations, based on [bjw-s-labs/esphome-config](https://github.com/bjw-s-labs/esphome-config).

Each root-level YAML file is a device. Subdirectories contain shared packages.

```sh
mise install
mise run deps
```

[fnox.toml](fnox.toml) maps the credentials in 1Password. `lint` uses dummy values.

# POIs

- The [air conditioning controller](android/myair.yaml) runs ESPHome on an Android wall tablet through [myair-esphome](https://github.com/hydazz/myair-esphome).
- The [coop door](coop-controller/) finds the end of its travel from motor current and travel time.
- The [water heater](water-heater.yaml) talks to an iStore 270L over RS485 with [esphome-hw211](https://github.com/sjtrny/esphome-hw211).
