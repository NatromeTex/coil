module main.controller;

import coil.web.MediaType;
import coil.web.RouteMapping;
import coil.web.httpMethod.Post;
import coil.web.RestController;
import coil.web.RequestBody;

import coil.http.Request;

import coil.Logger;

import main.request.BasicMathRequest;

@Logger
@RestController
@RouteMapping(value = "/math")
public class BasicMathController {

    @Post(value = "/add")
    public Float getAddition(@RequestBody BasicMathRequest request){
        log.info("Recieved request for addition with data {} and {}", request.A, request.B);
        return request.A + request.B;
    }

    @Post(value = "/sub")
    public Float getSubtraction(@RequestBody BasicMathRequest request){
        log.info("Recieved request for subtraction with data {} and {}", request.A, request.B);
        return request.A - request.B;
    }

    @Post(value = "/mul")
    public Float getMultiplication(@RequestBody BasicMathRequest request){
        log.info("Recieved request for multiplication with data {} and {}", request.A, request.B);
        return request.A * request.B;
    }

    @Post(value = "/div")
    public Float getDivision(@RequestBody BasicMathRequest request){
        log.info("Recieved request for division with data {} and {}", request.A, request.B);
        if (request.B == 0){
            log.error("Divisor cannot be 0");
            return null;
        }
        return request.A / request.B;
    }

}