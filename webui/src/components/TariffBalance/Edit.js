import { Component } from 'react';
import PropTypes from 'prop-types';

import withWidth, { SMALL } from 'helpers/with-width';
import { Form } from 'components';

const schema = {
  "title": "Tariff Balance",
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
    "data_total": {
      "type": "integer",
      "title": "Data Total (bytes)",
      "default": 0
    },
    "voice_total": {
      "type": "integer",
      "title": "Voice Total (seconds)",
      "default": 0
    },
    "sms_total": {
      "type": "integer",
      "title": "SMS Total (count)",
      "default": 0
    },
    "data_used": {
      "type": "integer",
      "title": "Data Used (bytes)",
      "default": 0
    },
    "data_reserved": {
      "type": "integer",
      "title": "Data Reserved (bytes)",
      "default": 0
    },
    "data_available": {
      "type": "integer",
      "title": "Data Available (bytes)",
      "default": 0
    },
    "voice_used": {
      "type": "integer",
      "title": "Voice Used (seconds)",
      "default": 0
    },
    "voice_reserved": {
      "type": "integer",
      "title": "Voice Reserved (seconds)",
      "default": 0
    },
    "voice_available": {
      "type": "integer",
      "title": "Voice Available (seconds)",
      "default": 0
    },
    "sms_used": {
      "type": "integer",
      "title": "SMS Used (count)",
      "default": 0
    },
    "sms_available": {
      "type": "integer",
      "title": "SMS Available (count)",
      "default": 0
    }
  }
};

const uiSchema = {
  "imsi" : {
    classNames: "col-xs-12",
  },
  "data_total" : {
    classNames: "col-xs-4",
  },
  "voice_total" : {
    classNames: "col-xs-4",
  },
  "sms_total" : {
    classNames: "col-xs-4",
  },
  "data_used" : {
    classNames: "col-xs-4",
    "ui:disabled": true
  },
  "data_reserved" : {
    classNames: "col-xs-4",
    "ui:disabled": true
  },
  "data_available" : {
    classNames: "col-xs-4",
    "ui:disabled": true
  },
  "voice_used" : {
    classNames: "col-xs-4",
    "ui:disabled": true
  },
  "voice_reserved" : {
    classNames: "col-xs-4",
    "ui:disabled": true
  },
  "voice_available" : {
    classNames: "col-xs-4",
    "ui:disabled": true
  },
  "sms_used" : {
    classNames: "col-xs-4",
    "ui:disabled": true
  },
  "sms_available" : {
    classNames: "col-xs-4",
    "ui:disabled": true
  }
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
    onError: PropTypes.func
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
      width,
      formData,
      availableImsiList,
    } = props;

    let state = {
      schema,
      uiSchema,
      formData,
    };

    if (action === 'update') {
      state.uiSchema = Object.assign({}, state.uiSchema, {
        "imsi": {
          "ui:disabled": true
        }
      });
    } else if (availableImsiList && availableImsiList.length > 0) {
      state = {
        ...state,
        schema: {
          ...state.schema,
          properties: {
            ...state.schema.properties,
            imsi: {
              ...state.schema.properties.imsi,
              enum: availableImsiList,
              enumNames: availableImsiList,
              default: availableImsiList[0],
            }
          }
        }
      };
    } else if (width !== SMALL) {
      state.uiSchema = Object.assign({}, state.uiSchema, {
        "imsi": {
          "ui:autofocus": true
        }
      });
    }

    return state;
  }

  handleChange = (formData) => {
    const prev = this.state.formData;

    if (!prev) return undefined;

    const dataTotalChanged = prev.data_total !== formData.data_total;
    const voiceTotalChanged = prev.voice_total !== formData.voice_total;
    const smsTotalChanged = prev.sms_total !== formData.sms_total;

    if (dataTotalChanged || voiceTotalChanged || smsTotalChanged) {
      const updated = Object.assign({}, formData);

      if (dataTotalChanged) {
        const newAvailable = (formData.data_total || 0) - (formData.data_used || 0) - (formData.data_reserved || 0);
        updated.data_available = Math.max(0, newAvailable);
      }

      if (voiceTotalChanged) {
        const newAvailable = (formData.voice_total || 0) - (formData.voice_used || 0) - (formData.voice_reserved || 0);
        updated.voice_available = Math.max(0, newAvailable);
      }

      if (smsTotalChanged) {
        const newAvailable = (formData.sms_total || 0) - (formData.sms_used || 0);
        updated.sms_available = Math.max(0, newAvailable);
      }

      this.setState({ formData: updated });
      return updated;
    }

    return undefined;
  }

  render() {
    const {
      handleChange
    } = this;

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
        title={(action === 'update') ? 'Edit Balance' : 'Create Balance'}
        schema={this.state.schema}
        uiSchema={this.state.uiSchema}
        formData={formData}
        isLoading={isLoading}
        validate={validate}
        onHide={onHide}
        onChange={handleChange}
        onSubmit={onSubmit}
        onError={onError}/>
    )
  }
}

export default withWidth()(Edit);
