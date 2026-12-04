module main.controller;

import coil.web.MediaType;
import coil.web.httpMethod.Get;
import coil.web.RouteMapping;
import coil.web.RestController;

import coil.http.Request;

import coil.Logger;

import main.constants.RouteConstants;

@Logger
@RestController
@RouteMapping(value = RouteConstants.BASE_ROUTE_HEALTH_CONTROLLER)
public class HealthController {

    @Get(value = RouteConstants.SHALLOW_HEALTH_CHECK)
    void getShallowHealthCheck(Request request){
        log.info("Shallow health check successful");
    }
}