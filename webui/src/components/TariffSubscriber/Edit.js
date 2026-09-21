import { Component } from 'react';
import PropTypes from 'prop-types';

import withWidth, { SMALL } from 'helpers/with-width';
import { Form } from 'components';

const schema = {
  "title": "Tariff Subscriber Configuration",
  "type": "object",
  "properties": {
    "imsi": {
      "type": "string",
      "title": "IMSI*",
      "required": true,
      "pattern": "^\\d+$",
      "maxLength": 15,
      "messages": {
        "pattern": "Only digits are allowed"
      }
    },
    "msisdn": {
      "type": "string",
      "title": "MSISDN",
      "maxLength": 15,
      "pattern": "^\\d+$",
      "messages": {
        "pattern": "Only digits are allowed"
      }
    },
    "status": {
      "type": "string",
      "title": "Status",
      "enum": ["active", "suspended"],
      "enumNames": ["Active", "Suspended"],
      "default": "active",
    },
    "plan_id": {
      "type": "string",
      "title": "Tariff Plan*",
      "required": true,
    },
  }
};

const uiSchema = {
  "imsi" : {
    classNames: "col-xs-12",
  },
  "msisdn" : {
    classNames: "col-xs-12",
  },
  "status" : {
    classNames: "col-xs-6",
  },
  "plan_id" : {
    classNames: "col-xs-6",
  },
}

class Edit extends Component {
  static propTypes = {
    visible: PropTypes.bool,
    action: PropTypes.string,
    formData: PropTypes.object,
    isLoading: PropTypes.bool,
    validate: PropTypes.func,
    onHide: PropTypes.func,
    onSubmit: PropTypes.func,
    onError: PropTypes.func,
    plans: PropTypes.arrayOf(PropTypes.object),
  }

  constructor(props) {
    super(props);

    this.state = this.getStateFromProps(props);
  }

  componentWillReceiveProps(nextProps) {
    this.setState(this.getStateFromProps(nextProps));
  }

  getStateFromProps(props) {
    const {
      action,
      plans,
      width,
      formData,
    } = props;

    let state = {
      schema,
      uiSchema,
      formData,
    };

    if (action === 'create' && plans && plans.length > 0) {
      state = {
        ...state,
        "schema" : {
          ...schema,
          "properties": {
            ...schema.properties,
            "plan_id": {
              ...schema.properties.plan_id,
              "enum": plans.map(plan => plan.plan_id || plan._id),
              "enumNames": plans.map(plan => plan.plan_id || plan._id),
              "default": plans.length > 0 ? (plans[0].plan_id || plans[0]._id) : undefined,
            }
          }
        }
      }
    }

    if (action === 'update') {
      state.uiSchema = Object.assign({}, state.uiSchema, {
        "imsi": {
          "ui:disabled": true
        }
      });

      if (plans && plans.length > 0) {
        state = {
          ...state,
          "schema" : {
            ...state.schema,
            "properties": {
              ...state.schema.properties,
              "plan_id": {
                ...state.schema.properties.plan_id,
                "enum": plans.map(plan => plan.plan_id || plan._id),
                "enumNames": plans.map(plan => plan.plan_id || plan._id),
                "default": plans.length > 0 ? (plans[0].plan_id || plans[0]._id) : undefined,
              }
            }
          }
        }
      }
    } else if (width !== SMALL) {
      state.uiSchema = Object.assign({}, state.uiSchema, {
        "imsi": {
          "ui:autofocus": true
        }
      });
    }

    return state;
  }

  render() {
    const {
      visible,
      action,
      isLoading,
      validate,
      onHide,
      onSubmit,
      onError
    } = this.props;

    const {
      formData
    } = this.state;

    return (
      <Form
        visible={isLoading ? false : visible}
        title={(action === 'update') ? 'Edit Tariff Subscriber' : 'Create Tariff Subscriber'}
        schema={this.state.schema}
        uiSchema={this.state.uiSchema}
        formData={formData}
        isLoading={isLoading}
        validate={validate}
        onHide={onHide}
        onSubmit={onSubmit}
        onError={onError}/>
    )
  }
}

export default withWidth()(Edit);
