# Podomation

An event-based response system, focusing on the use of automation.

## Idea

The idea behind this tool is to create PODs. A POD is a Promised Object Dispatch, which is basically an event handler, that has a cause and an effect. The cause is the event in question, and the effect is the dispatched procedure.

## Modular

Podomation is extremely modular. It allows one to write external, loadable modules which can be loaded on certain events, to handle the event.

For example, maybe when a GPIO pin is triggered, we want to send a POST request. We can then have a custom POST module, which then we call.

## Config File

The config file will contain something reminiscent of a programming language. This will allow us to easily specify some form of event, and what function / module to call to handle it.